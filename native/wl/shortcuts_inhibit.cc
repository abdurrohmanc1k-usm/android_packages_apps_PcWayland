#include "wl/shortcuts_inhibit.h"

#include <algorithm>

#include "keyboard-shortcuts-inhibit-unstable-v1-server-protocol.h"
#include "wl/seat.h"
#include "wl/server.h"
#include "wl/surface.h"
#include "wl/xdg.h"

namespace pcwl {
namespace {

constexpr uint32_t kInhibitVersion = 1;

ShortcutsInhibit::Inhibitor& inhibitorOf(wl_resource* r) {
    return *static_cast<ShortcutsInhibit::Inhibitor*>(wl_resource_get_user_data(r));
}

void destroyRequest(wl_client*, wl_resource* r) { wl_resource_destroy(r); }

const struct zwp_keyboard_shortcuts_inhibitor_v1_interface kInhibitorImpl = {destroyRequest};

void inhibitShortcuts(wl_client* client, wl_resource* r, uint32_t id, wl_resource* surfaceResource, wl_resource*) {
    auto& registry = *static_cast<ShortcutsInhibit*>(wl_resource_get_user_data(r));
    Surface* surface = Surface::from(surfaceResource);
    if (registry.isInhibited(surface)) {
        wl_resource_post_error(r, ZWP_KEYBOARD_SHORTCUTS_INHIBIT_MANAGER_V1_ERROR_ALREADY_INHIBITED,
                               "the surface is already inhibited");
        return;
    }
    wl_resource* resource = wl_resource_create(client, &zwp_keyboard_shortcuts_inhibitor_v1_interface, wl_resource_get_version(r), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    auto* inhibitor = new ShortcutsInhibit::Inhibitor();
    inhibitor->resource = resource;
    inhibitor->surface = surface;
    wl_resource_set_implementation(resource, &kInhibitorImpl, inhibitor, [](wl_resource* gone) {
        ShortcutsInhibit::Inhibitor& owner = inhibitorOf(gone);
        if (owner.surface) {
            wl_list_remove(&owner.surfaceDestroyed.link);
            owner.surface->server().shortcutsInhibit().remove(&owner);
        }
        delete &owner;
    });
    inhibitor->surfaceDestroyed.notify = [](wl_listener* l, void*) {
        ShortcutsInhibit::Inhibitor* owner = wl_container_of(l, owner, surfaceDestroyed);
        wl_list_remove(&owner->surfaceDestroyed.link);
        ShortcutsInhibit& list = owner->surface->server().shortcutsInhibit();
        owner->surface = nullptr;
        list.remove(owner);
    };
    wl_resource_add_destroy_listener(surfaceResource, &inhibitor->surfaceDestroyed);
    registry.add(inhibitor);
}

const struct zwp_keyboard_shortcuts_inhibit_manager_v1_interface kManagerImpl = {destroyRequest, inhibitShortcuts};

void bindManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    wl_resource* resource =
        wl_resource_create(client, &zwp_keyboard_shortcuts_inhibit_manager_v1_interface, int(version), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kManagerImpl, data, nullptr);
}

}  // namespace

ShortcutsInhibit::ShortcutsInhibit(Server& server) : server_(server) {
    wl_global_create(server.display(), &zwp_keyboard_shortcuts_inhibit_manager_v1_interface, kInhibitVersion, this,
                     bindManager);
}

void ShortcutsInhibit::add(Inhibitor* inhibitor) {
    inhibitors_.push_back(inhibitor);
    refresh();
}

void ShortcutsInhibit::remove(Inhibitor* inhibitor) {
    inhibitors_.erase(std::remove(inhibitors_.begin(), inhibitors_.end(), inhibitor), inhibitors_.end());
    refresh();
}

bool ShortcutsInhibit::isInhibited(const Surface* surface) const {
    return std::any_of(inhibitors_.begin(), inhibitors_.end(),
                       [&](const Inhibitor* inhibitor) { return inhibitor->surface == surface; });
}

WindowId ShortcutsInhibit::windowOf(const Inhibitor& inhibitor) const {
    Window* window = inhibitor.surface ? inhibitor.surface->window() : nullptr;
    return window ? window->id() : 0;
}

// The window has the keyboard (a popup of it may hold the focus) and the system has not taken the capture back.
bool ShortcutsInhibit::isWanted(const Inhibitor& inhibitor) const {
    WindowId window = windowOf(inhibitor);
    Seat& seat = server_.seat();
    return window && window == seat.keyboardWindow() && seat.keyboardFocus() && !inhibitor.isBroken;
}

void ShortcutsInhibit::refresh() {
    std::set<WindowId> wanted;
    for (Inhibitor* inhibitor : inhibitors_) {
        // A window that lost the keyboard may be captured again by its next focus.
        if (windowOf(*inhibitor) != server_.seat().keyboardWindow()) inhibitor->isBroken = false;
        bool isActive = isWanted(*inhibitor);
        if (isActive) wanted.insert(windowOf(*inhibitor));
        if (isActive == inhibitor->isActive) continue;
        inhibitor->isActive = isActive;
        if (isActive) zwp_keyboard_shortcuts_inhibitor_v1_send_active(inhibitor->resource);
        if (!isActive) zwp_keyboard_shortcuts_inhibitor_v1_send_inactive(inhibitor->resource);
    }
    std::set<WindowId> before = captured_;
    captured_ = wanted;
    for (WindowId window : before) {
        if (!wanted.count(window)) server_.scene().onKeyboardCapture(window, false);
    }
    for (WindowId window : wanted) {
        if (!before.count(window)) server_.scene().onKeyboardCapture(window, true);
    }
}

void ShortcutsInhibit::onCaptureEnded(WindowId window) {
    for (Inhibitor* inhibitor : inhibitors_) {
        if (windowOf(*inhibitor) == window) inhibitor->isBroken = true;
    }
    refresh();
}

}  // namespace pcwl
