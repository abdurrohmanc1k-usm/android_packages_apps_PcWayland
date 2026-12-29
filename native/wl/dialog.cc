#include "wl/dialog.h"

#include "wl/server.h"
#include "wl/xdg.h"
#include "xdg-dialog-v1-server-protocol.h"

namespace pcwl {
namespace {

constexpr uint32_t kDialogVersion = 1;

void destroyRequest(wl_client*, wl_resource* r) { wl_resource_destroy(r); }

// The dialog object's user data is its toplevel, null once the toplevel is gone (the object is inert then).
XdgToplevel* toplevelOf(wl_resource* r) { return static_cast<XdgToplevel*>(wl_resource_get_user_data(r)); }

void setModal(wl_client*, wl_resource* r) {
    if (XdgToplevel* toplevel = toplevelOf(r)) toplevel->setModal(true);
}

void unsetModal(wl_client*, wl_resource* r) {
    if (XdgToplevel* toplevel = toplevelOf(r)) toplevel->setModal(false);
}

const struct xdg_dialog_v1_interface kDialogImpl = {destroyRequest, setModal, unsetModal};

// Destroyed before its toplevel: the hint goes with it.
void onDialogDestroyed(wl_resource* r) {
    XdgToplevel* toplevel = toplevelOf(r);
    if (!toplevel) return;
    toplevel->setModal(false);
    toplevel->setDialog(nullptr);
}

void getXdgDialog(wl_client* client, wl_resource* r, uint32_t id, wl_resource* toplevelResource) {
    XdgToplevel* toplevel = XdgToplevel::from(toplevelResource);
    if (!toplevel) return;
    if (toplevel->dialog()) {
        wl_resource_post_error(r, XDG_WM_DIALOG_V1_ERROR_ALREADY_USED, "the toplevel already has an xdg_dialog_v1");
        return;
    }
    wl_resource* resource = wl_resource_create(client, &xdg_dialog_v1_interface, wl_resource_get_version(r), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kDialogImpl, toplevel, onDialogDestroyed);
    toplevel->setDialog(resource);
}

const struct xdg_wm_dialog_v1_interface kManagerImpl = {destroyRequest, getXdgDialog};

void bindManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &xdg_wm_dialog_v1_interface, int(version), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kManagerImpl, data, nullptr);
}

}  // namespace

void registerDialogs(Server& server) {
    wl_global_create(server.display(), &xdg_wm_dialog_v1_interface, kDialogVersion, &server, bindManager);
}

}  // namespace pcwl
