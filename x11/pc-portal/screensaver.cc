// org.freedesktop.ScreenSaver on the session bus: VLC, Firefox, Chromium, Kodi and most players call
// Inhibit(application, reason) while a video plays and UnInhibit(cookie) after. It goes to Android as the same
// wake lock the portal's Inhibit holds (screen bright, "portal.inhibit"); a caller that leaves the bus without
// UnInhibit loses its inhibitions. org.gnome.SessionManager is left alone: owning that name makes apps believe a
// GNOME session runs.
#include <map>

#include "portal.h"

namespace pcportal {
namespace {

constexpr char kName[] = "org.freedesktop.ScreenSaver";
constexpr char kInterface[] = "org.freedesktop.ScreenSaver";
// The freedesktop spec's path, and the one KDE's clients (and older ones) call.
constexpr const char* kPaths[] = {"/org/freedesktop/ScreenSaver", "/ScreenSaver"};
// A caller holds this many cookies at most.
constexpr size_t kMaxPerCaller = 16;

struct ScreenSaver;

struct Caller {
    ScreenSaver* owner = nullptr;
    std::string name;
    sd_bus_track* track = nullptr;
};

struct ScreenSaver {
    Portal& portal;
    std::map<uint32_t, std::string> lines;   // cookie -> what Android holds, sent again after a reconnection
    std::map<uint32_t, std::string> senders;  // cookie -> the bus name that took it
    std::map<std::string, Caller*> callers;
};

ScreenSaver& screenSaverOf(void* userdata) { return *static_cast<ScreenSaver*>(userdata); }

void release(ScreenSaver& saver, uint32_t cookie) {
    saver.senders.erase(cookie);
    if (!saver.lines.erase(cookie)) return;
    saver.portal.tell(JsonObject().text("type", "portal.uninhibit").number("id", int64_t(cookie)).line());
}

size_t countOf(const ScreenSaver& saver, const std::string& sender) {
    size_t count = 0;
    for (const auto& [cookie, name] : saver.senders) count += name == sender;
    return count;
}

// The caller's bus name went away: everything it held goes with it.
int onCallerGone(sd_bus_track* track, void* userdata) {
    auto* caller = static_cast<Caller*>(userdata);
    ScreenSaver& saver = *caller->owner;
    std::vector<uint32_t> held;
    for (const auto& [cookie, name] : saver.senders)
        if (name == caller->name) held.push_back(cookie);
    for (uint32_t cookie : held) release(saver, cookie);
    saver.callers.erase(caller->name);
    sd_bus_track_unref(track);
    delete caller;
    return 0;
}

int followCaller(ScreenSaver& saver, sd_bus_message* m, const std::string& sender) {
    if (saver.callers.count(sender)) return 0;
    auto* caller = new Caller{&saver, sender, nullptr};
    int r = sd_bus_track_new(saver.portal.bus(), &caller->track, onCallerGone, caller);
    if (r >= 0) r = sd_bus_track_add_sender(caller->track, m);
    if (r < 0) {
        sd_bus_track_unref(caller->track);
        delete caller;
        return r;
    }
    saver.callers[sender] = caller;
    return 0;
}

int onInhibit(sd_bus_message* m, void* userdata, sd_bus_error* error) {
    ScreenSaver& saver = screenSaverOf(userdata);
    const char *application = nullptr, *reason = nullptr;
    int r = sd_bus_message_read(m, "ss", &application, &reason);
    if (r < 0) return r;
    const char* senderName = sd_bus_message_get_sender(m);
    if (!senderName) return sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED, "no sender");
    std::string sender = senderName;
    if (countOf(saver, sender) >= kMaxPerCaller) return sd_bus_error_set(error, SD_BUS_ERROR_LIMITS_EXCEEDED, "too many inhibitions");
    if ((r = followCaller(saver, m, sender)) < 0) return r;
    uint32_t cookie = uint32_t(saver.portal.nextId());
    saver.lines[cookie] = buildInhibitLine(cookie, true, false, application, reason);
    saver.senders[cookie] = sender;
    saver.portal.tell(saver.lines[cookie]);
    return sd_bus_reply_method_return(m, "u", cookie);
}

// Only the caller that took a cookie gives it back.
int onUnInhibit(sd_bus_message* m, void* userdata, sd_bus_error*) {
    ScreenSaver& saver = screenSaverOf(userdata);
    uint32_t cookie = 0;
    int r = sd_bus_message_read(m, "u", &cookie);
    if (r < 0) return r;
    auto held = saver.senders.find(cookie);
    const char* sender = sd_bus_message_get_sender(m);
    if (held != saver.senders.end() && sender && held->second == sender) release(saver, cookie);
    return sd_bus_reply_method_return(m, "");
}

int onGetActive(sd_bus_message* m, void*, sd_bus_error*) { return sd_bus_reply_method_return(m, "b", 0); }

int onNothing(sd_bus_message* m, void*, sd_bus_error*) { return sd_bus_reply_method_return(m, ""); }

const sd_bus_vtable kVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Inhibit", "ss", "u", onInhibit, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("UnInhibit", "u", "", onUnInhibit, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetActive", "", "b", onGetActive, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SimulateUserActivity", "", "", onNothing, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

}  // namespace

// The name may belong to another service already: then this one is not served, and the portal still is.
int addScreenSaver(Portal& portal) {
    static ScreenSaver saver{portal, {}, {}, {}};
    portal.onAndroidReady([] {
        for (const auto& [cookie, line] : saver.lines) saver.portal.tell(line);
    });
    for (const char* path : kPaths) {
        int r = portal.addInterfaceAt(path, kInterface, kVtable, &saver);
        if (r < 0) return r;
    }
    sd_bus_request_name(portal.bus(), kName, 0);
    return 0;
}

}  // namespace pcportal
