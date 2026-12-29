// pc-mpris: the container session's media players (org.mpris.MediaPlayer2.* on the session bus: VLC, Spotify,
// Rhythmbox, Firefox, mpv...) shown in Android's media controls. Each player's state goes to PcWayland over the
// bridge, service "mpris" (packages/apps/PcWayland/BRIDGE.md), with its cover as bytes (Android cannot read the
// container's files); Android's Play, Pause, Next, Previous, Stop and Seek come back here and are called on the
// player. pc-containerd starts it with the session; it waits for the bus, and for Android whenever it is not there.
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <systemd/sd-bus.h>
#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "bridge.h"
#include "file_uri.h"
#include "json.h"
#include "player.h"
#include "sealed_fd.h"

using pcnotify::Bridge;
using pcnotify::Fields;
using pcnotify::JsonObject;

namespace pcmpris {
namespace {

constexpr char kService[] = "mpris";
constexpr int kBusWaitSeconds = 60;
constexpr uint64_t kMethodTimeoutUs = 1500000;  // a player that does not answer must not stop the others
constexpr off_t kMaxArtBytes = 8 << 20;

std::string bytesOfFile(const std::string& path) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY);
    if (fd < 0) return {};
    struct stat info;
    std::string bytes;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0 && info.st_size <= kMaxArtBytes) {
        bytes.resize(size_t(info.st_size));
        size_t done = 0;
        while (done < bytes.size()) {
            ssize_t count = read(fd, bytes.data() + done, bytes.size() - done);
            if (count <= 0) break;
            done += size_t(count);
        }
        bytes.resize(done);
    }
    close(fd);
    return bytes;
}

// The cover the player names (mpris:artUrl): only a file in the container can be read here.
std::string artOf(const Player& player) {
    if (player.artUrl.rfind(pcnotify::kFileScheme, 0) != 0) return {};
    std::string path = pcnotify::pathOfUri(player.artUrl);
    return path.empty() ? std::string() : bytesOfFile(path);
}

uint64_t numberOf(const Fields& fields, const char* key) {
    auto value = fields.find(key);
    return value == fields.end() ? 0 : std::strtoull(value->second.c_str(), nullptr, 10);
}

std::string textOf(const Fields& fields, const char* key) {
    auto value = fields.find(key);
    return value == fields.end() ? std::string() : value->second;
}

class Watcher {
public:
    explicit Watcher(sd_bus* bus) : bus_(bus), bridge_([this](const Fields& fields) { onBridgeMessage(fields); }) {}
    ~Watcher() {
        for (sd_bus_slot* slot : slots_) sd_bus_slot_unref(slot);
    }
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;

    int start();
    void keepBridge() { bridge_.keepConnected(helloLine()); }
    int msUntilWork() const { return bridge_.msUntilRetry(); }
    int bridgeFd() const { return bridge_.fd(); }
    void onBridgeEvents(short revents) { bridge_.onEvents(revents); }
    // After the bus is drained: each player that changed is told to Android once, whatever the number of its signals.
    void flush();

private:
    using Control = std::function<void(Watcher&, const Player&, const Fields&)>;

    static std::string helloLine() {
        return JsonObject().text("type", "hello").number("version", 1).raw("services", "[\"mpris\"]").line();
    }

    static int onNameOwnerChanged(sd_bus_message* m, void* userdata, sd_bus_error*);
    static int onPropertiesChanged(sd_bus_message* m, void* userdata, sd_bus_error*);
    static int onSeeked(sd_bus_message* m, void* userdata, sd_bus_error*);

    Player* playerOfSender(sd_bus_message* m);
    void add(const std::string& name, const std::string& owner);
    void forget(const std::string& name);
    bool isReady() const { return bridge_.isConnected() && readyConnection_ == bridge_.connection(); }
    void sendPlayer(Player& player);
    void sendAll();
    void onBridgeMessage(const Fields& fields);
    void onControl(const Fields& fields);
    void callPlayer(const Player& player, const char* method);
    void seek(const Player& player, const Fields& fields);

    static const std::map<std::string, Control>& controls();

    sd_bus* bus_;
    std::vector<sd_bus_slot*> slots_;
    Bridge bridge_;
    uint64_t readyConnection_ = 0;
    std::map<std::string, Player> players_;
    std::set<std::string> dirty_;
    std::map<std::string, std::string> artSent_;  // the artUrl Android has a cover for, by player
};

int Watcher::start() {
    sd_bus_set_method_call_timeout(bus_, kMethodTimeoutUs);
    struct Match {
        const char* sender;
        const char* path;
        const char* interface;
        const char* member;
        sd_bus_message_handler_t handler;
    };
    const Match matches[] = {
        {"org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged", onNameOwnerChanged},
        {nullptr, kObjectPath, "org.freedesktop.DBus.Properties", "PropertiesChanged", onPropertiesChanged},
        {nullptr, kObjectPath, kPlayerInterface, "Seeked", onSeeked},
    };
    for (const Match& match : matches) {
        sd_bus_slot* slot = nullptr;
        int r = sd_bus_match_signal(bus_, &slot, match.sender, match.path, match.interface, match.member, match.handler, this);
        if (r < 0) return r;
        slots_.push_back(slot);
    }
    char** names = nullptr;
    int r = sd_bus_list_names(bus_, &names, nullptr);
    if (r < 0) return r;
    for (char** name = names; name && *name; name++) {
        if (std::strncmp(*name, kNamePrefix, sizeof kNamePrefix - 1) == 0) {
            add(*name, "");
        }
        free(*name);
    }
    free(names);
    return 0;
}

// What signals say about a player is told by its unique name; a name that has changed owner is read again.
Player* Watcher::playerOfSender(sd_bus_message* m) {
    const char* sender = sd_bus_message_get_sender(m);
    if (!sender) return nullptr;
    for (auto& [name, player] : players_) {
        if (player.owner == sender) return &player;
    }
    return nullptr;
}

// An empty owner is looked up: a name found at start is not told by NameOwnerChanged.
void Watcher::add(const std::string& name, const std::string& owner) {
    Player player;
    player.name = name;
    player.owner = owner;
    sd_bus_creds* creds = nullptr;
    if (owner.empty() && sd_bus_get_name_creds(bus_, name.c_str(), SD_BUS_CREDS_UNIQUE_NAME, &creds) >= 0) {
        const char* unique = nullptr;
        if (sd_bus_creds_get_unique_name(creds, &unique) >= 0 && unique) player.owner = unique;
    }
    sd_bus_creds_unref(creds);
    if (refresh(bus_, player) < 0) return;
    refreshPosition(bus_, player);
    players_[name] = player;
    dirty_.insert(name);
}

void Watcher::forget(const std::string& name) {
    dirty_.erase(name);
    artSent_.erase(name);
    if (!players_.erase(name) || !isReady()) return;
    bridge_.send(JsonObject().text("type", "mpris.gone").text("id", name).line());
}

int Watcher::onNameOwnerChanged(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto* self = static_cast<Watcher*>(userdata);
    const char* name = nullptr;
    const char* oldOwner = nullptr;
    const char* newOwner = nullptr;
    if (sd_bus_message_read(m, "sss", &name, &oldOwner, &newOwner) < 0) return 0;
    if (std::strncmp(name, kNamePrefix, sizeof kNamePrefix - 1) != 0) return 0;
    if (*oldOwner) self->forget(name);
    if (*newOwner) self->add(name, newOwner);
    return 0;
}

// What changed is applied; a property the player only names as invalid is read again whole.
int Watcher::onPropertiesChanged(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto* self = static_cast<Watcher*>(userdata);
    Player* player = self->playerOfSender(m);
    const char* interface = nullptr;
    if (!player || sd_bus_message_read_basic(m, 's', &interface) < 0) return 0;
    if (std::strcmp(interface, kRootInterface) != 0 && std::strcmp(interface, kPlayerInterface) != 0) return 0;
    if (readProperties(m, *player) < 0) return 0;
    bool hasInvalidated = sd_bus_message_enter_container(m, 'a', "s") > 0 && sd_bus_message_peek_type(m, nullptr, nullptr) > 0;
    if (hasInvalidated) refresh(self->bus_, *player);
    self->dirty_.insert(player->name);
    return 0;
}

int Watcher::onSeeked(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto* self = static_cast<Watcher*>(userdata);
    if (Player* player = self->playerOfSender(m)) self->dirty_.insert(player->name);
    return 0;
}

// The whole state each time, the cover only when it is not the one Android has.
void Watcher::sendPlayer(Player& player) {
    refreshPosition(bus_, player);
    JsonObject line;
    line.text("type", "mpris.player").text("id", player.name).text("identity", player.identity);
    line.text("desktop_entry", player.desktopEntry).text("title", player.title).text("artist", player.artist);
    line.text("album", player.album).text("status", player.status);
    line.number("length_ms", player.lengthUs / 1000).number("position_ms", player.positionUs / 1000);
    line.number("rate_milli", int64_t(player.rate * 1000)).flag("can_play", player.canPlay).flag("can_pause", player.canPause);
    line.flag("can_next", player.canNext).flag("can_previous", player.canPrevious).flag("can_seek", player.canSeek);
    std::vector<int> fds;
    auto sent = artSent_.find(player.name);
    if (sent == artSent_.end() || sent->second != player.artUrl) {
        std::string art = artOf(player);
        int fd = art.empty() ? -1 : pctray::sealedFdOf("pc-mpris-art", art);
        if (fd >= 0) fds.push_back(fd);
        line.raw("art", fd >= 0 ? "{\"format\":\"png\",\"fd\":0}" : "null");
        artSent_[player.name] = player.artUrl;
    }
    line.number("fds", int64_t(fds.size()));
    bridge_.send(line.line(), fds);
    for (int fd : fds) close(fd);
}

void Watcher::flush() {
    std::set<std::string> names;
    names.swap(dirty_);
    if (!isReady()) return;
    for (const std::string& name : names) {
        auto player = players_.find(name);
        if (player != players_.end()) sendPlayer(player->second);
    }
}

// What Android forgot with the last connection goes again, covers included.
void Watcher::sendAll() {
    artSent_.clear();
    for (auto& [name, player] : players_) sendPlayer(player);
    dirty_.clear();
}

void Watcher::onBridgeMessage(const Fields& fields) {
    auto type = fields.find("type");
    if (type == fields.end()) return;
    if (type->second == "mpris.control") return onControl(fields);
    if (type->second != "hello") return;
    auto services = fields.find("services");
    if (services == fields.end() || services->second.find(std::string("\"") + kService + "\"") == std::string::npos) return;
    readyConnection_ = bridge_.connection();
    sendAll();
}

void Watcher::callPlayer(const Player& player, const char* method) {
    sd_bus_call_method_async(bus_, nullptr, player.name.c_str(), kObjectPath, kPlayerInterface, method, nullptr, nullptr, "");
}

// SetPosition names the track it applies to; a player that gave none is moved by the distance to the position.
void Watcher::seek(const Player& player, const Fields& fields) {
    int64_t positionUs = int64_t(numberOf(fields, "position_ms")) * 1000;
    if (player.trackId.empty()) {
        sd_bus_call_method_async(bus_, nullptr, player.name.c_str(), kObjectPath, kPlayerInterface, "Seek", nullptr, nullptr,
                                 "x", positionUs - player.positionUs);
        return;
    }
    sd_bus_call_method_async(bus_, nullptr, player.name.c_str(), kObjectPath, kPlayerInterface, "SetPosition", nullptr, nullptr,
                             "ox", player.trackId.c_str(), positionUs);
}

const std::map<std::string, Watcher::Control>& Watcher::controls() {
    static const std::map<std::string, Control> kControls = {
        {"play", [](Watcher& w, const Player& p, const Fields&) { w.callPlayer(p, "Play"); }},
        {"pause", [](Watcher& w, const Player& p, const Fields&) { w.callPlayer(p, "Pause"); }},
        {"next", [](Watcher& w, const Player& p, const Fields&) { w.callPlayer(p, "Next"); }},
        {"previous", [](Watcher& w, const Player& p, const Fields&) { w.callPlayer(p, "Previous"); }},
        {"stop", [](Watcher& w, const Player& p, const Fields&) { w.callPlayer(p, "Stop"); }},
        {"seek", [](Watcher& w, const Player& p, const Fields& f) { w.seek(p, f); }},
    };
    return kControls;
}

// Only a player this session knows is called, by what Android names.
void Watcher::onControl(const Fields& fields) {
    auto player = players_.find(textOf(fields, "id"));
    auto control = controls().find(textOf(fields, "action"));
    if (player == players_.end() || control == controls().end()) return;
    control->second(*this, player->second, fields);
}

sd_bus* openBus() {
    for (int i = 0; i < kBusWaitSeconds; i++) {
        sd_bus* bus = nullptr;
        if (sd_bus_open_user(&bus) >= 0) return bus;
        sleep(1);
    }
    return nullptr;
}

int sooner(int a, int b) { return a < 0 ? b : b < 0 || a < b ? a : b; }

int msUntilBusTimeout(sd_bus* bus) {
    uint64_t busTimeout = 0;
    if (sd_bus_get_timeout(bus, &busTimeout) < 0 || busTimeout == UINT64_MAX) return -1;
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = uint64_t(ts.tv_sec) * 1000000 + uint64_t(ts.tv_nsec) / 1000;
    return busTimeout > now ? int((busTimeout - now + 999) / 1000) : 0;
}

}  // namespace
}  // namespace pcmpris

int main() {
    sd_bus* bus = pcmpris::openBus();
    if (!bus) {
        std::fprintf(stderr, "pc-mpris: no session bus\n");
        return 1;
    }
    pcmpris::Watcher watcher(bus);
    int r = watcher.start();
    if (r < 0) {
        std::fprintf(stderr, "pc-mpris: cannot watch the players (%s)\n", std::strerror(-r));
        return 1;
    }
    for (;;) {
        for (int processed = 1; processed > 0;) {
            processed = sd_bus_process(bus, nullptr);
            if (processed < 0) {
                std::fprintf(stderr, "pc-mpris: session bus lost (%s)\n", std::strerror(-processed));
                return 1;
            }
        }
        watcher.flush();
        watcher.keepBridge();
        pollfd fds[2] = {{sd_bus_get_fd(bus), short(sd_bus_get_events(bus)), 0}, {watcher.bridgeFd(), POLLIN, 0}};
        int timeoutMs = pcmpris::sooner(watcher.msUntilWork(), pcmpris::msUntilBusTimeout(bus));
        if (poll(fds, 2, timeoutMs) < 0 && errno != EINTR) break;
        if (fds[1].revents) watcher.onBridgeEvents(fds[1].revents);
    }
    sd_bus_flush_close_unref(bus);
    return 1;
}
