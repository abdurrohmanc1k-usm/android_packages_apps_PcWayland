#include "wl/toplevel_icon.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

#include "core/cursor.h"
#include "wl/buffer.h"
#include "wl/scene.h"
#include "wl/server.h"
#include "wl/xdg.h"
#include "xdg-toplevel-icon-v1-server-protocol.h"

namespace pcwl {
namespace {

constexpr uint32_t kIconVersion = 1;
// The size the compositor would like (icon_size): Android scales the task icon down from it.
constexpr int32_t kPreferredSize = 128;
// Larger buffers are not kept: the task icon is a small bitmap, and a client may send anything.
constexpr int32_t kMaxIconSize = 512;
constexpr size_t kMaxNameBytes = 256;

void destroyRequest(wl_client*, wl_resource* r) { wl_resource_destroy(r); }

// ---- xdg_toplevel_icon_v1 ----

struct IconBuilder {
    WindowIcon icon;
    bool isImmutable = false;
};

IconBuilder& builderOf(wl_resource* r) { return *static_cast<IconBuilder*>(wl_resource_get_user_data(r)); }

bool requireMutable(wl_resource* r) {
    if (!builderOf(r).isImmutable) return true;
    wl_resource_post_error(r, XDG_TOPLEVEL_ICON_V1_ERROR_IMMUTABLE, "the icon is already set on a toplevel");
    return false;
}

void iconSetName(wl_client*, wl_resource* r, const char* name) {
    if (!requireMutable(r)) return;
    builderOf(r).icon.name.assign(name, std::min(std::string_view(name).size(), kMaxNameBytes));
}

// Squares in wl_shm only; the scale does not matter, the largest pixel size wins. A bigger square than the one kept replaces it (the buffer of the same size added again
// replaces its pixels); one over the cap is accepted and not kept.
void iconAddBuffer(wl_client*, wl_resource* r, wl_resource* bufferResource, int32_t /*scale*/) {
    if (!requireMutable(r)) return;
    Buffer* buffer = Buffer::fromResource(bufferResource);
    bool isSquareShm = buffer && buffer->kind() == Buffer::Kind::Shm && buffer->width() > 0 &&
                       buffer->width() == buffer->height();
    if (!isSquareShm) {
        wl_resource_post_error(r, XDG_TOPLEVEL_ICON_V1_ERROR_INVALID_BUFFER, "the buffer must be a square wl_shm one");
        return;
    }
    WindowIcon& icon = builderOf(r).icon;
    if (buffer->width() > kMaxIconSize || buffer->width() < icon.size) return;
    buffer->readShm([&](const uint8_t* data, int32_t stride) {
        std::vector<uint32_t> pixels = cursorPixelsOf(data, stride, buffer->width(), buffer->height(), buffer->drmFormat());
        if (pixels.empty()) return;
        icon.size = buffer->width();
        icon.pixels = std::move(pixels);
    });
}

const struct xdg_toplevel_icon_v1_interface kIconImpl = {destroyRequest, iconSetName, iconAddBuffer};

// ---- xdg_toplevel_icon_manager_v1 ----

void managerCreateIcon(wl_client* client, wl_resource* r, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &xdg_toplevel_icon_v1_interface, wl_resource_get_version(r), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kIconImpl, new IconBuilder(),
                                   [](wl_resource* gone) { delete &builderOf(gone); });
}

// A null icon, and one with neither a name nor pixels, reset the icon.
void managerSetIcon(wl_client*, wl_resource*, wl_resource* toplevelResource, wl_resource* iconResource) {
    XdgToplevel* toplevel = XdgToplevel::from(toplevelResource);
    if (!toplevel) return;
    if (!iconResource) return toplevel->setIcon({});
    IconBuilder& builder = builderOf(iconResource);
    builder.isImmutable = true;
    toplevel->setIcon(builder.icon);
}

const struct xdg_toplevel_icon_manager_v1_interface kManagerImpl = {destroyRequest, managerCreateIcon, managerSetIcon};

void bindManager(wl_client* client, void*, uint32_t version, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &xdg_toplevel_icon_manager_v1_interface, int(version), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kManagerImpl, nullptr, nullptr);
    xdg_toplevel_icon_manager_v1_send_icon_size(resource, kPreferredSize);
    xdg_toplevel_icon_manager_v1_send_done(resource);
}

}  // namespace

ToplevelIcons::ToplevelIcons(Server& server) {
    wl_global_create(server.display(), &xdg_toplevel_icon_manager_v1_interface, kIconVersion, this, bindManager);
}

}  // namespace pcwl
