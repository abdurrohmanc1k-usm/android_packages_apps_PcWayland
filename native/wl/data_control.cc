#include "wl/data_control.h"

#include <unistd.h>

#include <algorithm>
#include <string>

#include "ext-data-control-v1-server-protocol.h"
#include "wl/data_source.h"
#include "wl/primary_selection.h"
#include "wl/selection.h"
#include "wl/server.h"
#include "wlr-data-control-unstable-v1-server-protocol.h"

namespace pcwl {
namespace {

constexpr uint32_t kUsedSourceError = 1;
constexpr uint32_t kInvalidOfferError = 1;

// The generated calls of one of the two protocols. Everything else (requests, bookkeeping) is shared.
struct Flavor {
    const wl_interface* device;
    const wl_interface* source;
    const wl_interface* offer;
    int primaryVersion;  // first device version that has the primary selection
    void (*sendDataOffer)(wl_resource* device, wl_resource* offer);
    void (*sendSelection)(wl_resource* device, wl_resource* offer);
    void (*sendPrimarySelection)(wl_resource* device, wl_resource* offer);
    void (*sendOffer)(wl_resource* offer, const char* mime);
    void (*sendSend)(wl_resource* source, const char* mime, int fd);
    void (*sendCancelled)(wl_resource* source);
};

const Flavor kExtFlavor = {
    &ext_data_control_device_v1_interface,
    &ext_data_control_source_v1_interface,
    &ext_data_control_offer_v1_interface,
    1,
    ext_data_control_device_v1_send_data_offer,
    ext_data_control_device_v1_send_selection,
    ext_data_control_device_v1_send_primary_selection,
    ext_data_control_offer_v1_send_offer,
    ext_data_control_source_v1_send_send,
    ext_data_control_source_v1_send_cancelled,
};

const Flavor kWlrFlavor = {
    &zwlr_data_control_device_v1_interface,
    &zwlr_data_control_source_v1_interface,
    &zwlr_data_control_offer_v1_interface,
    2,
    zwlr_data_control_device_v1_send_data_offer,
    zwlr_data_control_device_v1_send_selection,
    zwlr_data_control_device_v1_send_primary_selection,
    zwlr_data_control_offer_v1_send_offer,
    zwlr_data_control_source_v1_send_send,
    zwlr_data_control_source_v1_send_cancelled,
};

constexpr int kExtVersion = 1;
constexpr int kWlrVersion = 2;

struct ManagerData {
    DataControl* control = nullptr;
    const Flavor* flavor = nullptr;
};

struct DeviceData {
    DataControl* control = nullptr;
    const Flavor* flavor = nullptr;
};

// A data-control source: what an app offers for the clipboard or the primary selection.
struct SourceData : DataSource {
    DataControl* control = nullptr;
    const Flavor* flavor = nullptr;
    wl_resource* resource = nullptr;
    std::vector<std::string> mimes;
    bool isUsed = false;

    wl_client* client() const override { return wl_resource_get_client(resource); }
    const std::vector<std::string>& offered() const override { return mimes; }
    void requestSend(const char* mime, int fd) override { flavor->sendSend(resource, mime, fd); }
    void cancel() override { flavor->sendCancelled(resource); }
};

// What an offer was made for: the regular selection's generation, or the primary selection's source (a
// paste after either moved on is dropped).
struct OfferData {
    DataControl* control = nullptr;
    bool isPrimary = false;
    uint64_t generation = 0;
    DataSource* primarySource = nullptr;
};

void destroyRequest(wl_client*, wl_resource* r) { wl_resource_destroy(r); }

template <typename T>
T& dataOf(wl_resource* r) {
    return *static_cast<T*>(wl_resource_get_user_data(r));
}

// ---- source ----

void sourceOffer(wl_client*, wl_resource* r, const char* mime) {
    auto& source = dataOf<SourceData>(r);
    if (source.isUsed) return wl_resource_post_error(r, kInvalidOfferError, "offer after set_selection");
    source.mimes.push_back(mime);
}

// Both protocols share the layout of their source interface: offer, destroy.
const struct ext_data_control_source_v1_interface kExtSourceImpl = {sourceOffer, destroyRequest};
const struct zwlr_data_control_source_v1_interface kWlrSourceImpl = {sourceOffer, destroyRequest};

// ---- offer ----

void offerReceive(wl_client*, wl_resource* r, const char* mime, int32_t fd) {
    auto& offer = dataOf<OfferData>(r);
    Server& server = offer.control->server();
    if (offer.isPrimary) return server.primarySelection().receive(offer.primarySource, mime, fd);
    // Selection::receive refuses an offer of an older selection and closes the pipe.
    server.selection().receive(offer.generation, mime, fd);
}

const struct ext_data_control_offer_v1_interface kExtOfferImpl = {offerReceive, destroyRequest};
const struct zwlr_data_control_offer_v1_interface kWlrOfferImpl = {offerReceive, destroyRequest};

const void* offerImplOf(const Flavor* flavor) {
    return flavor == &kExtFlavor ? static_cast<const void*>(&kExtOfferImpl) : &kWlrOfferImpl;
}

const void* sourceImplOf(const Flavor* flavor) {
    return flavor == &kExtFlavor ? static_cast<const void*>(&kExtSourceImpl) : &kWlrSourceImpl;
}

// ---- device ----

bool takeSource(wl_resource* device, wl_resource* source, SourceData*& out) {
    out = source ? &dataOf<SourceData>(source) : nullptr;
    if (!out) return true;
    if (out->isUsed) {
        wl_resource_post_error(device, kUsedSourceError, "source already used");
        return false;
    }
    out->isUsed = true;
    return true;
}

void deviceSetSelection(wl_client* client, wl_resource* r, wl_resource* source) {
    SourceData* data = nullptr;
    if (!takeSource(r, source, data)) return;
    dataOf<DeviceData>(r).control->server().selection().setSelection(client, data);
}

void deviceSetPrimarySelection(wl_client* client, wl_resource* r, wl_resource* source) {
    SourceData* data = nullptr;
    if (!takeSource(r, source, data)) return;
    dataOf<DeviceData>(r).control->server().primarySelection().setSelection(client, data);
}

const struct ext_data_control_device_v1_interface kExtDeviceImpl = {deviceSetSelection, destroyRequest,
                                                                    deviceSetPrimarySelection};
const struct zwlr_data_control_device_v1_interface kWlrDeviceImpl = {deviceSetSelection, destroyRequest,
                                                                     deviceSetPrimarySelection};

const void* deviceImplOf(const Flavor* flavor) {
    return flavor == &kExtFlavor ? static_cast<const void*>(&kExtDeviceImpl) : &kWlrDeviceImpl;
}

// ---- manager ----

void managerCreateSource(wl_client* client, wl_resource* r, uint32_t id) {
    const Flavor* flavor = dataOf<ManagerData>(r).flavor;
    wl_resource* resource = wl_resource_create(client, flavor->source, 1, id);
    if (!resource) return wl_client_post_no_memory(client);
    auto* data = new SourceData;
    data->control = dataOf<ManagerData>(r).control;
    data->flavor = flavor;
    data->resource = resource;
    wl_resource_set_implementation(resource, sourceImplOf(flavor), data, [](wl_resource* source) {
        auto* gone = &dataOf<SourceData>(source);
        // Each selection ignores a source it does not hold.
        gone->control->server().selection().onSourceDestroyed(gone);
        gone->control->server().primarySelection().onSourceDestroyed(gone);
        delete gone;
    });
}

void managerGetDevice(wl_client* client, wl_resource* r, uint32_t id, wl_resource*) {
    const ManagerData& manager = dataOf<ManagerData>(r);
    wl_resource* resource = wl_resource_create(client, manager.flavor->device, wl_resource_get_version(r), id);
    if (!resource) return wl_client_post_no_memory(client);
    wl_resource_set_implementation(resource, deviceImplOf(manager.flavor), new DeviceData{manager.control, manager.flavor},
                                   [](wl_resource* device) {
                                       auto* gone = &dataOf<DeviceData>(device);
                                       gone->control->removeDevice(device);
                                       delete gone;
                                   });
    manager.control->addDevice(resource);
}

const struct ext_data_control_manager_v1_interface kExtManagerImpl = {managerCreateSource, managerGetDevice,
                                                                      destroyRequest};
const struct zwlr_data_control_manager_v1_interface kWlrManagerImpl = {managerCreateSource, managerGetDevice,
                                                                       destroyRequest};

struct Registration {
    const wl_interface* manager;
    int version;
    const void* impl;
    ManagerData data;
};

// The manager resource keeps its flavor in the global's data; the bind callback copies it per resource.
void bindManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    auto* registration = static_cast<Registration*>(data);
    wl_resource* resource = wl_resource_create(client, registration->manager, int(version), id);
    if (!resource) return wl_client_post_no_memory(client);
    wl_resource_set_implementation(resource, registration->impl, &registration->data, nullptr);
}

// ---- sending what the selections hold ----

DeviceData& deviceOf(wl_resource* device) { return dataOf<DeviceData>(device); }

// An offer for [mimes] followed by the selection event; no types is a cleared selection.
void sendTo(wl_resource* device, const std::vector<std::string>& mimes, const OfferData& made, bool isPrimary) {
    const Flavor& flavor = *deviceOf(device).flavor;
    auto send = isPrimary ? flavor.sendPrimarySelection : flavor.sendSelection;
    if (isPrimary && wl_resource_get_version(device) < flavor.primaryVersion) return;
    if (mimes.empty()) return send(device, nullptr);
    wl_client* client = wl_resource_get_client(device);
    wl_resource* offer = wl_resource_create(client, flavor.offer, 1, 0);
    if (!offer) return wl_client_post_no_memory(client);
    wl_resource_set_implementation(offer, offerImplOf(&flavor), new OfferData(made),
                                   [](wl_resource* r) { delete &dataOf<OfferData>(r); });
    flavor.sendDataOffer(device, offer);
    for (const std::string& mime : mimes) flavor.sendOffer(offer, mime.c_str());
    send(device, offer);
}

}  // namespace

DataControl::DataControl(Server& server) : server_(server) {
    // Leaked on purpose: the globals live as long as the display, and the registrations are two constants.
    static Registration ext{&ext_data_control_manager_v1_interface, kExtVersion, &kExtManagerImpl, {nullptr, &kExtFlavor}};
    static Registration wlr{&zwlr_data_control_manager_v1_interface, kWlrVersion, &kWlrManagerImpl, {nullptr, &kWlrFlavor}};
    ext.data.control = this;
    wlr.data.control = this;
    for (Registration* registration : {&ext, &wlr}) {
        wl_global_create(server.display(), registration->manager, registration->version, registration, bindManager);
    }
}

DataControl::~DataControl() = default;

void DataControl::addDevice(wl_resource* device) {
    devices_.push_back(device);
    Selection& selection = server_.selection();
    sendTo(device, selection.currentMimes(), OfferData{this, false, selection.generation(), nullptr}, false);
    DataSource* primary = server_.primarySelection().source();
    sendTo(device, primary ? primary->offered() : std::vector<std::string>{}, OfferData{this, true, 0, primary}, true);
}

void DataControl::removeDevice(wl_resource* device) { std::erase(devices_, device); }

void DataControl::onSelectionChanged() {
    Selection& selection = server_.selection();
    std::vector<std::string> mimes = selection.currentMimes();
    for (wl_resource* device : devices_) {
        sendTo(device, mimes, OfferData{this, false, selection.generation(), nullptr}, false);
    }
}

void DataControl::onPrimaryChanged() {
    DataSource* primary = server_.primarySelection().source();
    std::vector<std::string> mimes = primary ? primary->offered() : std::vector<std::string>{};
    for (wl_resource* device : devices_) {
        sendTo(device, mimes, OfferData{this, true, 0, primary}, true);
    }
}

}  // namespace pcwl
