// org.freedesktop.impl.portal.Account: an app asks who the person is (a profile form, a chat's first run).
// Android asks the person first ("portal.account") and answers with the Android user's name and, when it has one,
// the photo saved in the shared home. The id is the container's login.
#include <pwd.h>
#include <unistd.h>

#include <cstdlib>

#include "portal.h"

namespace pcportal {
namespace {

constexpr char kInterface[] = "org.freedesktop.impl.portal.Account";

// The container's login: what the app knows the person as.
std::string loginOf() {
    const struct passwd* entry = getpwuid(getuid());
    if (entry && entry->pw_name && *entry->pw_name) return entry->pw_name;
    const char* user = std::getenv("USER");
    return user ? user : "";
}

int writeInformation(sd_bus_message* reply, const Fields& answer) {
    std::string login = loginOf();
    std::string name = textOf(answer, "name");
    std::vector<std::string> paths = parseStringList(textOf(answer, "paths"));
    int r = appendEntry(reply, "id", "s", login.c_str());
    if (r >= 0) r = appendEntry(reply, "name", "s", (name.empty() ? login : name).c_str());
    if (r >= 0 && !paths.empty()) r = appendEntry(reply, "image", "s", fileUriOf(paths.front()).c_str());
    return r;
}

int onGetUserInformation(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto& portal = *static_cast<Portal*>(userdata);
    const char *handle = nullptr, *appId = nullptr, *parent = nullptr, *reason = "";
    int r = sd_bus_message_read(m, "oss", &handle, &appId, &parent);
    if (r >= 0) r = readOptions(m, {{"reason", [&](sd_bus_message* v) { return readVariant(v, 's', &reason); }}});
    if (r < 0) return r;
    const char* home = std::getenv("PC_STORAGE");
    if (!home || !*home) home = std::getenv("HOME");
    uint64_t id = portal.nextId();
    JsonObject line;
    line.text("type", "portal.account").number("id", int64_t(id)).text("home", home ? home : "");
    line.text("app_id", appId).text("reason", reason).text("parent_window", parent);
    return portal.ask(m, handle, id, line, writeInformation);
}

const sd_bus_vtable kVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetUserInformation", "ossa{sv}", "ua{sv}", onGetUserInformation, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

}  // namespace

int addAccount(Portal& portal) { return portal.addInterface(kInterface, kVtable, &portal); }

}  // namespace pcportal
