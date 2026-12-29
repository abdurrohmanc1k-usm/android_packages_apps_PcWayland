// org.freedesktop.impl.portal.Wallpaper: an app offers a picture as the wallpaper. pc-portal opens the file itself (a
// document portal path is not one Android can read) and sends it over the bridge ("portal.wallpaper"); Android shows
// the picture and asks the person, then sets it as the Android wallpaper. The answer is the response only.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "portal.h"

namespace pcportal {
namespace {

constexpr char kInterface[] = "org.freedesktop.impl.portal.Wallpaper";

// The file of a file:// URI as a descriptor, -1 when it is not a plain file.
int openPicture(const std::string& uri) {
    std::string path = pathOfFileUri(uri);
    if (path.empty()) return -1;
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd >= 0 && (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode))) {
        close(fd);
        return -1;
    }
    return fd;
}

int onSetWallpaperUri(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto& portal = *static_cast<Portal*>(userdata);
    const char *handle = nullptr, *appId = nullptr, *parent = nullptr, *uri = nullptr, *setOn = "both";
    int r = sd_bus_message_read(m, "osss", &handle, &appId, &parent, &uri);
    if (r >= 0) r = readOptions(m, {{"set-on", [&](sd_bus_message* v) { return readVariant(v, 's', &setOn); }}});
    if (r < 0) return r;
    int fd = openPicture(uri);
    if (fd < 0) return sd_bus_reply_method_return(m, "u", kResponseFailed);
    uint64_t id = portal.nextId();
    JsonObject line;
    line.text("type", "portal.wallpaper").number("id", int64_t(id)).text("app_id", appId).text("set_on", setOn);
    line.text("parent_window", parent).number("fd", 0).number("fds", 1);
    int sent = portal.askThen(m, handle, id, line,
                              [](sd_bus_message* call, uint32_t response, const Fields&) {
                                  sd_bus_reply_method_return(call, "u", response);
                              },
                              fd);
    close(fd);
    return sent;
}

const sd_bus_vtable kVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("SetWallpaperURI", "osssa{sv}", "u", onSetWallpaperUri, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

}  // namespace

int addWallpaper(Portal& portal) { return portal.addInterface(kInterface, kVtable, &portal); }

}  // namespace pcportal
