#include "player.h"

#include <cerrno>
#include <functional>
#include <map>
#include <string>

namespace pcmpris {
namespace {

using Setter = std::function<bool(Player&, sd_bus_message*)>;

// The value the cursor is on, whatever number type the player used for it.
bool readReal(sd_bus_message* m, double& out) {
    char type = 0;
    if (sd_bus_message_peek_type(m, &type, nullptr) <= 0) return false;
    union {
        int64_t x;
        uint64_t t;
        int32_t i;
        uint32_t u;
        int16_t n;
        uint16_t q;
        uint8_t y;
        double d;
    } v{};
    if (std::string("xtiunqyd").find(type) == std::string::npos || sd_bus_message_read_basic(m, type, &v) < 0) return false;
    switch (type) {
        case 'x': out = double(v.x); break;
        case 't': out = double(v.t); break;
        case 'i': out = double(v.i); break;
        case 'u': out = double(v.u); break;
        case 'n': out = double(v.n); break;
        case 'q': out = double(v.q); break;
        case 'y': out = double(v.y); break;
        default: out = v.d; break;
    }
    return true;
}

bool readText(sd_bus_message* m, std::string& out) {
    char type = 0;
    if (sd_bus_message_peek_type(m, &type, nullptr) <= 0 || (type != 's' && type != 'o')) return false;
    const char* text = nullptr;
    if (sd_bus_message_read_basic(m, type, &text) < 0) return false;
    out = text ? text : "";
    return true;
}

bool readFlag(sd_bus_message* m, bool& out) {
    char type = 0;
    if (sd_bus_message_peek_type(m, &type, nullptr) <= 0 || type != 'b') return false;
    int value = 0;
    if (sd_bus_message_read_basic(m, 'b', &value) < 0) return false;
    out = value != 0;
    return true;
}

// xesam:artist is a list of names (a player may send one string): they are joined.
bool readNames(sd_bus_message* m, std::string& out) {
    char type = 0;
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, &type, &contents) <= 0) return false;
    if (type == 's') return readText(m, out);
    if (type != 'a' || std::string(contents) != "s" || sd_bus_message_enter_container(m, 'a', "s") < 0) return false;
    out.clear();
    const char* name = nullptr;
    while (sd_bus_message_read_basic(m, 's', &name) > 0) out += (out.empty() ? "" : ", ") + std::string(name);
    return sd_bus_message_exit_container(m) >= 0;
}

// Walks an a{sv}: each known key's setter reads its value (the variant is entered for it); the others are skipped.
int forEachEntry(sd_bus_message* m, const std::map<std::string, Setter>& setters, Player& player) {
    int r = sd_bus_message_enter_container(m, 'a', "{sv}");
    if (r < 0) return r;
    while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
        const char* key = nullptr;
        r = sd_bus_message_read_basic(m, 's', &key);
        if (r < 0) return r;
        char type = 0;
        const char* contents = nullptr;
        r = sd_bus_message_peek_type(m, &type, &contents);
        if (r < 0) return r;
        std::string signature = contents;
        r = sd_bus_message_enter_container(m, 'v', signature.c_str());
        if (r < 0) return r;
        auto setter = setters.find(key);
        bool isRead = setter != setters.end() && setter->second(player, m);
        if (!isRead) {
            r = sd_bus_message_skip(m, signature.c_str());
            if (r < 0) return r;
        }
        r = sd_bus_message_exit_container(m);
        if (r < 0) return r;
        r = sd_bus_message_exit_container(m);
        if (r < 0) return r;
    }
    if (r < 0) return r;
    return sd_bus_message_exit_container(m);
}

const std::map<std::string, Setter> kMetadata = {
    {"xesam:title", [](Player& p, sd_bus_message* m) { return readText(m, p.title); }},
    {"xesam:artist", [](Player& p, sd_bus_message* m) { return readNames(m, p.artist); }},
    {"xesam:album", [](Player& p, sd_bus_message* m) { return readText(m, p.album); }},
    {"mpris:artUrl", [](Player& p, sd_bus_message* m) { return readText(m, p.artUrl); }},
    {"mpris:trackid", [](Player& p, sd_bus_message* m) { return readText(m, p.trackId); }},
    {"mpris:length",
     [](Player& p, sd_bus_message* m) {
         double value = 0;
         bool isRead = readReal(m, value);
         if (isRead) p.lengthUs = int64_t(value);
         return isRead;
     }},
};

// A new Metadata replaces the old whole: what the track does not say is empty, not the last track's.
bool readMetadata(Player& p, sd_bus_message* m) {
    p.title.clear();
    p.artist.clear();
    p.album.clear();
    p.artUrl.clear();
    p.trackId.clear();
    p.lengthUs = 0;
    return forEachEntry(m, kMetadata, p) >= 0;
}

bool readRate(Player& p, sd_bus_message* m) {
    double rate = 0;
    bool isRead = readReal(m, rate);
    if (isRead) p.rate = rate > 0 ? rate : 1.0;
    return isRead;
}

bool readPositionValue(Player& p, sd_bus_message* m) {
    double value = 0;
    bool isRead = readReal(m, value);
    if (isRead) p.positionUs = int64_t(value);
    return isRead;
}

const std::map<std::string, Setter> kProperties = {
    {"Identity", [](Player& p, sd_bus_message* m) { return readText(m, p.identity); }},
    {"DesktopEntry", [](Player& p, sd_bus_message* m) { return readText(m, p.desktopEntry); }},
    {"PlaybackStatus", [](Player& p, sd_bus_message* m) { return readText(m, p.status); }},
    {"Metadata", readMetadata},
    {"Rate", readRate},
    {"Position", readPositionValue},
    {"CanPlay", [](Player& p, sd_bus_message* m) { return readFlag(m, p.canPlay); }},
    {"CanPause", [](Player& p, sd_bus_message* m) { return readFlag(m, p.canPause); }},
    {"CanGoNext", [](Player& p, sd_bus_message* m) { return readFlag(m, p.canNext); }},
    {"CanGoPrevious", [](Player& p, sd_bus_message* m) { return readFlag(m, p.canPrevious); }},
    {"CanSeek", [](Player& p, sd_bus_message* m) { return readFlag(m, p.canSeek); }},
};

int getAll(sd_bus* bus, Player& player, const char* interface) {
    sd_bus_message* reply = nullptr;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(bus, player.name.c_str(), kObjectPath, "org.freedesktop.DBus.Properties", "GetAll", &error,
                               &reply, "s", interface);
    sd_bus_error_free(&error);
    if (r < 0) return r;
    r = readProperties(reply, player);
    sd_bus_message_unref(reply);
    return r;
}

}  // namespace

int readProperties(sd_bus_message* m, Player& player) { return forEachEntry(m, kProperties, player); }

// The root interface has the name and the desktop entry; a player without it still plays.
int refresh(sd_bus* bus, Player& player) {
    getAll(bus, player, kRootInterface);
    return getAll(bus, player, kPlayerInterface);
}

int refreshPosition(sd_bus* bus, Player& player) {
    sd_bus_message* reply = nullptr;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(bus, player.name.c_str(), kObjectPath, "org.freedesktop.DBus.Properties", "Get", &error, &reply,
                               "ss", kPlayerInterface, "Position");
    sd_bus_error_free(&error);
    if (r < 0) return r;
    char type = 0;
    const char* contents = nullptr;
    r = sd_bus_message_peek_type(reply, &type, &contents);
    if (r >= 0 && type == 'v' && (r = sd_bus_message_enter_container(reply, 'v', contents)) >= 0) {
        r = readPositionValue(player, reply) ? 0 : -EBADMSG;
    }
    sd_bus_message_unref(reply);
    return r;
}

}  // namespace pcmpris
