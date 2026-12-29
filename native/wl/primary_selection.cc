#include "wl/primary_selection.h"

#include <unistd.h>

#include <algorithm>

#include "primary-selection-unstable-v1-server-protocol.h"
#include "wl/data_control.h"
#include "wl/server.h"

namespace pcwl {
namespace {

constexpr uint32_t kPrimaryVersion = 1;

wl_resource* createResource(wl_client* client, const wl_interface* interface, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, interface, int(kPrimaryVersion), id);
    if (!resource) wl_client_post_no_memory(client);
    return resource;
}

void destroyRequest(wl_client*, wl_resource* r) { wl_resource_destroy(r); }

PrimarySelection& primaryOf(wl_resource* r) {
    return *static_cast<PrimarySelection*>(wl_resource_get_user_data(r));
}

struct SourceData : DataSource {
    PrimarySelection* primary = nullptr;
    wl_resource* resource = nullptr;
    std::vector<std::string> mimes;

    wl_client* client() const override { return wl_resource_get_client(resource); }
    const std::vector<std::string>& offered() const override { return mimes; }
    void requestSend(const char* mime, int fd) override {
        zwp_primary_selection_source_v1_send_send(resource, mime, fd);
    }
    void cancel() override { zwp_primary_selection_source_v1_send_cancelled(resource); }
};

SourceData& sourceOf(wl_resource* r) { return *static_cast<SourceData*>(wl_resource_get_user_data(r)); }

// The offer remembers the source it was made for: a paste after the selection moved on is dropped.
struct OfferData {
    PrimarySelection* primary = nullptr;
    DataSource* source = nullptr;
};

OfferData& offerOf(wl_resource* r) { return *static_cast<OfferData*>(wl_resource_get_user_data(r)); }

// ---- zwp_primary_selection_source_v1 ----

void sourceOffer(wl_client*, wl_resource* r, const char* mime) { sourceOf(r).mimes.push_back(mime); }

const struct zwp_primary_selection_source_v1_interface kSourceImpl = {sourceOffer, destroyRequest};

// ---- zwp_primary_selection_offer_v1 ----

void offerReceive(wl_client*, wl_resource* r, const char* mime, int32_t fd) {
    OfferData& offer = offerOf(r);
    offer.primary->receive(offer.source, mime, fd);
}

const struct zwp_primary_selection_offer_v1_interface kOfferImpl = {offerReceive, destroyRequest};

// ---- zwp_primary_selection_device_v1 ----

void deviceSetSelection(wl_client* client, wl_resource* r, wl_resource* source, uint32_t) {
    primaryOf(r).setSelection(client, source ? &sourceOf(source) : nullptr);
}

const struct zwp_primary_selection_device_v1_interface kDeviceImpl = {deviceSetSelection, destroyRequest};

// ---- zwp_primary_selection_device_manager_v1 ----

void managerCreateSource(wl_client* client, wl_resource* r, uint32_t id) {
    wl_resource* resource = createResource(client, &zwp_primary_selection_source_v1_interface, id);
    if (!resource) return;
    auto* data = new SourceData;
    data->primary = &primaryOf(r);
    data->resource = resource;
    wl_resource_set_implementation(resource, &kSourceImpl, data, [](wl_resource* source) {
        SourceData* gone = &sourceOf(source);
        gone->primary->onSourceDestroyed(gone);
        delete gone;
    });
}

void managerGetDevice(wl_client* client, wl_resource* r, uint32_t id, wl_resource*) {
    wl_resource* resource = createResource(client, &zwp_primary_selection_device_v1_interface, id);
    if (!resource) return;
    PrimarySelection& primary = primaryOf(r);
    wl_resource_set_implementation(resource, &kDeviceImpl, &primary,
                                   [](wl_resource* device) { primaryOf(device).removeDevice(device); });
    primary.addDevice(resource);
}

const struct zwp_primary_selection_device_manager_v1_interface kManagerImpl = {managerCreateSource,
                                                                               managerGetDevice, destroyRequest};

void bindManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &zwp_primary_selection_device_manager_v1_interface,
                                               int(version), id);
    if (!resource) return wl_client_post_no_memory(client);
    wl_resource_set_implementation(resource, &kManagerImpl, data, nullptr);
}

}  // namespace

PrimarySelection::PrimarySelection(Server& server) : server_(server) {
    wl_global_create(server.display(), &zwp_primary_selection_device_manager_v1_interface, kPrimaryVersion, this,
                     bindManager);
}

PrimarySelection::~PrimarySelection() = default;

void PrimarySelection::addDevice(wl_resource* device) {
    devices_.push_back(device);
    if (wl_resource_get_client(device) == focus_) sendSelectionTo(device);
}

void PrimarySelection::removeDevice(wl_resource* device) { std::erase(devices_, device); }

void PrimarySelection::onKeyboardFocus(wl_client* client) {
    focus_ = client;
    for (wl_resource* device : devices_) {
        if (wl_resource_get_client(device) == focus_) sendSelectionTo(device);
    }
}

void PrimarySelection::sendSelectionTo(wl_resource* device) {
    if (!source_) return zwp_primary_selection_device_v1_send_selection(device, nullptr);
    wl_client* client = wl_resource_get_client(device);
    wl_resource* offer = wl_resource_create(client, &zwp_primary_selection_offer_v1_interface,
                                            int(kPrimaryVersion), 0);
    if (!offer) return wl_client_post_no_memory(client);
    wl_resource_set_implementation(offer, &kOfferImpl, new OfferData{this, source_},
                                   [](wl_resource* r) { delete &offerOf(r); });
    zwp_primary_selection_device_v1_send_data_offer(device, offer);
    for (const std::string& mime : source_->offered()) {
        zwp_primary_selection_offer_v1_send_offer(offer, mime.c_str());
    }
    zwp_primary_selection_device_v1_send_selection(device, offer);
}

// A client clears only its own selection.
void PrimarySelection::setSelection(wl_client* client, DataSource* source) {
    if (!source && (!source_ || source_->client() != client)) return;
    if (source && source == source_) return;
    if (source_) source_->cancel();
    source_ = source;
    announce();
}

void PrimarySelection::onSourceDestroyed(DataSource* source) {
    if (source_ != source) return;
    source_ = nullptr;
    announce();
}

void PrimarySelection::announce() {
    for (wl_resource* device : devices_) {
        if (wl_resource_get_client(device) == focus_) sendSelectionTo(device);
    }
    server_.dataControl().onPrimaryChanged();
}

void PrimarySelection::receive(DataSource* source, const char* mime, int fd) {
    auto isOffered = [&] {
        if (!source || source != source_) return false;
        const std::vector<std::string>& mimes = source->offered();
        return std::find(mimes.begin(), mimes.end(), mime) != mimes.end();
    };
    if (isOffered()) source->requestSend(mime, fd);
    close(fd);
}

}  // namespace pcwl
