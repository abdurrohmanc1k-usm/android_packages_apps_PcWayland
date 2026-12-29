// org.freedesktop.impl.portal.Access: xdg-desktop-portal's permission questions (a screenshot without a
// dialog, running in the background...) asked in an Android dialog ("portal.access"). The Camera portal has no
// backend interface of its own: the frontend asks through this one, with the icon below, and that question goes to
// Android's camera answer for the container ("portal.camera_access"), the same one pc-camera's streams need.
#include <cstring>

#include "portal.h"

namespace pcportal {
namespace {

constexpr char kInterface[] = "org.freedesktop.impl.portal.Access";
// xdg-desktop-portal's camera.c passes this icon with its camera question, and only with it.
constexpr char kCameraIcon[] = "camera-web-symbolic";

int onAccessDialog(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto& portal = *static_cast<Portal*>(userdata);
    const char *handle = nullptr, *appId = nullptr, *parent = nullptr, *title = nullptr, *subtitle = nullptr,
               *body = nullptr, *denyLabel = "", *grantLabel = "", *icon = "";
    int r = sd_bus_message_read(m, "osssss", &handle, &appId, &parent, &title, &subtitle, &body);
    if (r >= 0) r = readOptions(m, {
        {"deny_label", [&](sd_bus_message* v) { return readVariant(v, 's', &denyLabel); }},
        {"grant_label", [&](sd_bus_message* v) { return readVariant(v, 's', &grantLabel); }},
        {"icon", [&](sd_bus_message* v) { return readVariant(v, 's', &icon); }},
    });
    if (r < 0) return r;
    uint64_t id = portal.nextId();
    if (std::strcmp(icon, kCameraIcon) == 0) {
        JsonObject camera;
        camera.text("type", "portal.camera_access").number("id", int64_t(id)).text("app_id", appId);
        return portal.ask(m, handle, id, camera, nullptr);
    }
    JsonObject line;
    line.text("type", "portal.access").number("id", int64_t(id)).text("app_id", appId).text("title", title);
    line.text("subtitle", subtitle).text("body", body).text("deny_label", denyLabel).text("grant_label", grantLabel);
    line.text("parent_window", parent);
    return portal.ask(m, handle, id, line, nullptr);
}

const sd_bus_vtable kVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("AccessDialog", "osssssa{sv}", "ua{sv}", onAccessDialog, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

}  // namespace

int addAccess(Portal& portal) { return portal.addInterface(kInterface, kVtable, &portal); }

}  // namespace pcportal
