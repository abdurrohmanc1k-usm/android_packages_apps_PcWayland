#include "wl/idle_inhibit.h"

#include <algorithm>
#include <iterator>

#include "idle-inhibit-unstable-v1-server-protocol.h"
#include "wl/server.h"
#include "wl/surface.h"
#include "wl/xdg.h"

namespace pcwl {
namespace {

constexpr uint32_t kIdleInhibitVersion = 1;

IdleInhibit& managerOf(wl_resource* r) { return *static_cast<IdleInhibit*>(wl_resource_get_user_data(r)); }

IdleInhibit::Inhibitor& inhibitorOf(wl_resource* r) {
    return *static_cast<IdleInhibit::Inhibitor*>(wl_resource_get_user_data(r));
}

void destroyRequest(wl_client*, wl_resource* r) { wl_resource_destroy(r); }

const struct zwp_idle_inhibitor_v1_interface kInhibitorImpl = {destroyRequest};

void createInhibitor(wl_client* client, wl_resource* r, uint32_t id, wl_resource* surfaceResource) {
    IdleInhibit& manager = managerOf(r);
    wl_resource* resource = wl_resource_create(client, &zwp_idle_inhibitor_v1_interface, wl_resource_get_version(r), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    auto* inhibitor = new IdleInhibit::Inhibitor{resource, Surface::from(surfaceResource), &manager};
    wl_resource_set_implementation(resource, &kInhibitorImpl, inhibitor, [](wl_resource* gone) {
        IdleInhibit::Inhibitor* released = &inhibitorOf(gone);
        released->owner->remove(released);
        delete released;
    });
    manager.add(inhibitor);
}

const struct zwp_idle_inhibit_manager_v1_interface kManagerImpl = {destroyRequest, createInhibitor};

void bindManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &zwp_idle_inhibit_manager_v1_interface, int(version), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kManagerImpl, data, nullptr);
}

}  // namespace

IdleInhibit::IdleInhibit(Server& server) : server_(server) {
    wl_global_create(server.display(), &zwp_idle_inhibit_manager_v1_interface, kIdleInhibitVersion, this, bindManager);
}

void IdleInhibit::add(Inhibitor* inhibitor) {
    inhibitors_.push_back(inhibitor);
    refresh();
}

void IdleInhibit::remove(Inhibitor* inhibitor) {
    std::erase(inhibitors_, inhibitor);
    refresh();
}

void IdleInhibit::onSurfaceGone(Surface& surface) {
    for (Inhibitor* inhibitor : inhibitors_)
        if (inhibitor->surface == &surface) inhibitor->surface = nullptr;
    refresh();
}

void IdleInhibit::onWindowGone(WindowId window) { reported_.erase(window); }

// Only a mapped window the Android side knows holds an inhibition: a surface that is not shown inhibits nothing.
std::set<WindowId> IdleInhibit::windowsHeld() const {
    std::set<WindowId> held;
    for (const Inhibitor* inhibitor : inhibitors_) {
        Window* window = inhibitor->surface ? inhibitor->surface->window() : nullptr;
        if (window && window->hasAnnounced && window->isMapped()) held.insert(window->id());
    }
    return held;
}

void IdleInhibit::refresh() {
    if (inhibitors_.empty() && reported_.empty()) return;
    std::set<WindowId> held = windowsHeld();
    std::set<WindowId> released, taken;
    std::set_difference(reported_.begin(), reported_.end(), held.begin(), held.end(), std::inserter(released, released.end()));
    std::set_difference(held.begin(), held.end(), reported_.begin(), reported_.end(), std::inserter(taken, taken.end()));
    reported_ = std::move(held);
    for (WindowId window : released) server_.scene().onWindowIdleInhibit(window, false);
    for (WindowId window : taken) server_.scene().onWindowIdleInhibit(window, true);
}

}  // namespace pcwl
