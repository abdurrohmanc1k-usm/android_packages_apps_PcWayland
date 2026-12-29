// The Location portal's source: xdg-desktop-portal asks GeoClue2 on the system bus (there is no backend interface
// for it), and no GeoClue runs in a container. pc-portal owns org.freedesktop.GeoClue2 there instead, as the few
// calls that portal makes need it: Manager.GetClient, the client's DesktopId, RequestedAccuracyLevel,
// DistanceThreshold and TimeThreshold, Start and Stop, and the LocationUpdated signal with a Location object.
// Start asks Android ("portal.location_start"), which feeds LocationManager's fixes ("portal.location") for as long
// as the client runs, with Android's location permission and the thresholds and accuracy the app asked for;
// "portal.location_stopped" says Android cannot (no permission, location off). Everything a client held goes
// again after a new hello. The bus is the container's own system bus (pc-system-bus, README "Session"), which
// the bundle's system-bus.conf lets this name be owned.
#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cstdlib>
#include <functional>

#include "portal.h"

namespace pcportal {
namespace {

constexpr char kName[] = "org.freedesktop.GeoClue2";
constexpr char kManagerPath[] = "/org/freedesktop/GeoClue2/Manager";
constexpr char kClientRoot[] = "/org/freedesktop/GeoClue2/Client";
constexpr char kManagerInterface[] = "org.freedesktop.GeoClue2.Manager";
constexpr char kClientInterface[] = "org.freedesktop.GeoClue2.Client";
constexpr char kLocationInterface[] = "org.freedesktop.GeoClue2.Location";
constexpr uint32_t kAccuracyExact = 5;
constexpr size_t kMaxClients = 32;
constexpr int kRetryMs = 15000;
constexpr double kUnknownAltitude = -DBL_MAX;
constexpr double kUnknown = -1.0;

struct Place {
    double latitude = 0, longitude = 0, accuracy = 0, altitude = kUnknownAltitude, speed = kUnknown, heading = kUnknown;
    uint64_t millis = 0;
};

struct Client {
    std::string sender;
    std::string desktopId;
    uint32_t accuracy = 0, distance = 0, time = 0;
    bool isActive = false;
    uint64_t id = 0;  // Android's name for the running client
    std::string location = "/";
    std::string startLine;
    std::vector<std::string> places;  // the Location objects still served, the oldest first
};

int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

class Geoclue {
public:
    explicit Geoclue(Portal& portal) : portal_(portal) {}

    void keep() {
        if (!bus_ && nowMs() >= retryAt_) connect();
    }
    int msUntilRetry() const { return bus_ ? -1 : int(std::max<int64_t>(0, retryAt_ - nowMs())); }

    void onLocation(const Fields& fields);
    void onStopped(const Fields& fields);
    void resendStarts();

    std::string createClient(const char* sender);
    Client* clientAt(const std::string& path) {
        auto found = clients_.find(path);
        return found == clients_.end() ? nullptr : &found->second;
    }
    const Place* placeAt(const std::string& path) const {
        auto found = places_.find(path);
        return found == places_.end() ? nullptr : &found->second;
    }
    void deleteClient(const std::string& path);
    void start(const std::string& path);
    void stop(const std::string& path);
    std::string findClient(const char* sender) const {
        for (const auto& [path, client] : clients_)
            if (client.sender == sender) return path;
        return "";
    }

private:
    void connect();
    void drop();
    void onBusEvents();
    void emitActive(const std::string& path);

    Portal& portal_;
    sd_bus* bus_ = nullptr;
    std::vector<sd_bus_slot*> slots_;
    int64_t retryAt_ = 0;
    std::map<std::string, Client> clients_;
    std::map<std::string, Place> places_;
    uint32_t lastClient_ = 0;
    uint32_t lastPlace_ = 0;
};

Geoclue& geoclueOf(void* userdata) { return *static_cast<Geoclue*>(userdata); }

// Manager

int onGetClient(sd_bus_message* m, void* userdata, sd_bus_error*) {
    Geoclue& geoclue = geoclueOf(userdata);
    const char* sender = sd_bus_message_get_sender(m);
    std::string path = geoclue.findClient(sender ? sender : "");
    if (path.empty()) path = geoclue.createClient(sender ? sender : "");
    if (path.empty()) return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_LIMITS_EXCEEDED, "Too many clients");
    return sd_bus_reply_method_return(m, "o", path.c_str());
}

int onCreateClient(sd_bus_message* m, void* userdata, sd_bus_error*) {
    const char* sender = sd_bus_message_get_sender(m);
    std::string path = geoclueOf(userdata).createClient(sender ? sender : "");
    if (path.empty()) return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_LIMITS_EXCEEDED, "Too many clients");
    return sd_bus_reply_method_return(m, "o", path.c_str());
}

int onDeleteClient(sd_bus_message* m, void* userdata, sd_bus_error*) {
    const char* path = nullptr;
    int r = sd_bus_message_read(m, "o", &path);
    if (r < 0) return r;
    geoclueOf(userdata).deleteClient(path);
    return sd_bus_reply_method_return(m, "");
}

// Authorization is the frontend's (the permission store) and Android's: no agent is needed.
int onAddAgent(sd_bus_message* m, void*, sd_bus_error*) { return sd_bus_reply_method_return(m, ""); }

int onGetInUse(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*, sd_bus_error*) {
    return sd_bus_message_append(reply, "b", 0);
}

int onGetAvailableAccuracy(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*, sd_bus_error*) {
    return sd_bus_message_append(reply, "u", kAccuracyExact);
}

const sd_bus_vtable kManagerVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetClient", "", "o", onGetClient, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CreateClient", "", "o", onCreateClient, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DeleteClient", "o", "", onDeleteClient, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AddAgent", "s", "", onAddAgent, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("InUse", "b", onGetInUse, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("AvailableAccuracyLevel", "u", onGetAvailableAccuracy, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_VTABLE_END,
};

// Client: one getter and one setter, each by the property's name.

using ClientReader = std::function<int(const Client&, sd_bus_message*)>;
using ClientWriter = std::function<int(Client&, sd_bus_message*)>;

int onGetClientProperty(sd_bus*, const char* path, const char*, const char* property, sd_bus_message* reply, void* userdata,
                        sd_bus_error*) {
    static const std::map<std::string, ClientReader> kReaders = {
        {"Location", [](const Client& c, sd_bus_message* r) { return sd_bus_message_append(r, "o", c.location.c_str()); }},
        {"DistanceThreshold", [](const Client& c, sd_bus_message* r) { return sd_bus_message_append(r, "u", c.distance); }},
        {"TimeThreshold", [](const Client& c, sd_bus_message* r) { return sd_bus_message_append(r, "u", c.time); }},
        {"DesktopId", [](const Client& c, sd_bus_message* r) { return sd_bus_message_append(r, "s", c.desktopId.c_str()); }},
        {"RequestedAccuracyLevel", [](const Client& c, sd_bus_message* r) { return sd_bus_message_append(r, "u", c.accuracy); }},
        {"Active", [](const Client& c, sd_bus_message* r) { return sd_bus_message_append(r, "b", c.isActive ? 1 : 0); }},
    };
    const Client* client = geoclueOf(userdata).clientAt(path);
    auto reader = kReaders.find(property);
    if (!client || reader == kReaders.end()) return -ENOENT;
    return reader->second(*client, reply);
}

int onSetClientProperty(sd_bus*, const char* path, const char*, const char* property, sd_bus_message* value, void* userdata,
                        sd_bus_error*) {
    static const std::map<std::string, ClientWriter> kWriters = {
        {"DistanceThreshold", [](Client& c, sd_bus_message* v) { return sd_bus_message_read(v, "u", &c.distance); }},
        {"TimeThreshold", [](Client& c, sd_bus_message* v) { return sd_bus_message_read(v, "u", &c.time); }},
        {"RequestedAccuracyLevel", [](Client& c, sd_bus_message* v) { return sd_bus_message_read(v, "u", &c.accuracy); }},
        {"DesktopId", [](Client& c, sd_bus_message* v) {
             const char* id = nullptr;
             int r = sd_bus_message_read(v, "s", &id);
             if (r >= 0) c.desktopId = id;
             return r;
         }},
    };
    Client* client = geoclueOf(userdata).clientAt(path);
    auto writer = kWriters.find(property);
    if (!client || writer == kWriters.end()) return -ENOENT;
    return writer->second(*client, value) < 0 ? -EINVAL : 1;
}

int onStart(sd_bus_message* m, void* userdata, sd_bus_error*) {
    geoclueOf(userdata).start(sd_bus_message_get_path(m));
    return sd_bus_reply_method_return(m, "");
}

int onStop(sd_bus_message* m, void* userdata, sd_bus_error*) {
    geoclueOf(userdata).stop(sd_bus_message_get_path(m));
    return sd_bus_reply_method_return(m, "");
}

const sd_bus_vtable kClientVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Start", "", "", onStart, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Stop", "", "", onStop, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("Location", "o", onGetClientProperty, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_WRITABLE_PROPERTY("DistanceThreshold", "u", onGetClientProperty, onSetClientProperty, 0, 0),
    SD_BUS_WRITABLE_PROPERTY("TimeThreshold", "u", onGetClientProperty, onSetClientProperty, 0, 0),
    SD_BUS_WRITABLE_PROPERTY("DesktopId", "s", onGetClientProperty, onSetClientProperty, 0, 0),
    SD_BUS_WRITABLE_PROPERTY("RequestedAccuracyLevel", "u", onGetClientProperty, onSetClientProperty, 0, 0),
    SD_BUS_PROPERTY("Active", "b", onGetClientProperty, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_SIGNAL("LocationUpdated", "oo", 0),
    SD_BUS_VTABLE_END,
};

// Location

int onGetPlaceProperty(sd_bus*, const char* path, const char*, const char* property, sd_bus_message* reply, void* userdata,
                       sd_bus_error*) {
    const Place* place = geoclueOf(userdata).placeAt(path);
    if (!place) return -ENOENT;
    const std::map<std::string, double> numbers = {
        {"Latitude", place->latitude}, {"Longitude", place->longitude}, {"Accuracy", place->accuracy},
        {"Altitude", place->altitude}, {"Speed", place->speed},         {"Heading", place->heading},
    };
    auto number = numbers.find(property);
    if (number != numbers.end()) return sd_bus_message_append(reply, "d", number->second);
    if (std::string(property) == "Description") return sd_bus_message_append(reply, "s", "");
    return sd_bus_message_append(reply, "(tt)", place->millis / 1000, (place->millis % 1000) * 1000);
}

const sd_bus_vtable kLocationVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Latitude", "d", onGetPlaceProperty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Longitude", "d", onGetPlaceProperty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Accuracy", "d", onGetPlaceProperty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Altitude", "d", onGetPlaceProperty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Speed", "d", onGetPlaceProperty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Heading", "d", onGetPlaceProperty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Description", "s", onGetPlaceProperty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Timestamp", "(tt)", onGetPlaceProperty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_VTABLE_END,
};

std::string clientLine(uint64_t id, const Client& client) {
    JsonObject line;
    line.text("type", "portal.location_start").number("id", int64_t(id)).text("app_id", client.desktopId);
    line.number("accuracy", client.accuracy).number("distance", client.distance).number("time", client.time);
    return line.line();
}

std::string clientPathOf(uint32_t number) { return std::string(kClientRoot) + "/" + std::to_string(number); }

std::string Geoclue::createClient(const char* sender) {
    if (clients_.size() >= kMaxClients) return "";
    std::string path = clientPathOf(++lastClient_);
    Client client;
    client.sender = sender;
    clients_[path] = client;
    return path;
}

void Geoclue::deleteClient(const std::string& path) {
    stop(path);
    Client* client = clientAt(path);
    if (!client) return;
    for (const std::string& place : client->places) places_.erase(place);
    clients_.erase(path);
}

// Android runs it: the line is kept, to go again after a reconnection.
void Geoclue::start(const std::string& path) {
    Client* client = clientAt(path);
    if (!client || client->isActive) return;
    client->isActive = true;
    client->id = portal_.nextId();
    client->startLine = clientLine(client->id, *client);
    portal_.tell(client->startLine);
    emitActive(path);
}

void Geoclue::stop(const std::string& path) {
    Client* client = clientAt(path);
    if (!client || !client->isActive) return;
    client->isActive = false;
    portal_.tell(JsonObject().text("type", "portal.location_stop").number("id", int64_t(client->id)).line());
    client->startLine.clear();
    emitActive(path);
}

void Geoclue::emitActive(const std::string& path) {
    if (bus_) sd_bus_emit_properties_changed(bus_, path.c_str(), kClientInterface, "Active", nullptr);
}

void Geoclue::resendStarts() {
    for (const auto& [path, client] : clients_)
        if (client.isActive) portal_.tell(client.startLine);
}

// Each fix is a new Location object, as GeoClue makes them; the older ones stay served for a client still reading them.
void Geoclue::onLocation(const Fields& fields) {
    uint64_t id = std::strtoull(textOf(fields, "id").c_str(), nullptr, 10);
    auto number = [&fields](const char* key, double otherwise) {
        std::string text = textOf(fields, key);
        return text.empty() ? otherwise : std::strtod(text.c_str(), nullptr);
    };
    for (auto& [path, client] : clients_) {
        if (!bus_ || !client.isActive || client.id != id) continue;
        Place place;
        place.latitude = number("latitude", 0);
        place.longitude = number("longitude", 0);
        place.accuracy = number("accuracy", kUnknown);
        place.altitude = number("altitude", kUnknownAltitude);
        place.speed = number("speed", kUnknown);
        place.heading = number("heading", kUnknown);
        place.millis = uint64_t(number("time", 0));
        std::string next = path + "/Location/" + std::to_string(++lastPlace_);
        std::string previous = client.location;
        places_[next] = place;
        client.places.push_back(next);
        while (client.places.size() > 3) {
            places_.erase(client.places.front());
            client.places.erase(client.places.begin());
        }
        client.location = next;
        sd_bus_emit_properties_changed(bus_, path.c_str(), kClientInterface, "Location", nullptr);
        sd_bus_emit_signal(bus_, path.c_str(), kClientInterface, "LocationUpdated", "oo", previous.c_str(), next.c_str());
        return;
    }
}

// Android cannot run it (no permission, location off): the client is not active any more.
void Geoclue::onStopped(const Fields& fields) {
    uint64_t id = std::strtoull(textOf(fields, "id").c_str(), nullptr, 10);
    for (auto& [path, client] : clients_) {
        if (!client.isActive || client.id != id) continue;
        client.isActive = false;
        client.startLine.clear();
        emitActive(path);
    }
}

void Geoclue::connect() {
    retryAt_ = nowMs() + kRetryMs;
    sd_bus* bus = nullptr;
    if (sd_bus_open_system(&bus) < 0) return;
    sd_bus_slot* slot = nullptr;
    int r = sd_bus_add_object_vtable(bus, &slot, kManagerPath, kManagerInterface, kManagerVtable, this);
    if (r >= 0) slots_.push_back(slot);
    for (const auto& [interface, vtable] : {std::pair<const char*, const sd_bus_vtable*>{kClientInterface, kClientVtable},
                                            {kLocationInterface, kLocationVtable}}) {
        if (r < 0) break;
        slot = nullptr;
        r = sd_bus_add_fallback_vtable(bus, &slot, kClientRoot, interface, vtable, nullptr, this);
        if (r >= 0) slots_.push_back(slot);
    }
    if (r >= 0) r = sd_bus_request_name(bus, kName, 0);
    if (r < 0) {
        for (sd_bus_slot* s : slots_) sd_bus_slot_unref(s);
        slots_.clear();
        sd_bus_flush_close_unref(bus);
        return;
    }
    bus_ = bus;
    portal_.watch(sd_bus_get_fd(bus_), [this](short) { onBusEvents(); });
}

void Geoclue::onBusEvents() {
    int processed = 1;
    while (processed > 0) processed = sd_bus_process(bus_, nullptr);
    if (processed < 0) return drop();
    sd_bus_flush(bus_);
}

// The system bus went away: the clients went with it, and Android lets the fixes go.
void Geoclue::drop() {
    portal_.unwatch(sd_bus_get_fd(bus_));
    for (auto& [path, client] : clients_)
        if (client.isActive) stop(path);
    for (sd_bus_slot* slot : slots_) sd_bus_slot_unref(slot);
    slots_.clear();
    clients_.clear();
    places_.clear();
    sd_bus_flush_close_unref(bus_);
    bus_ = nullptr;
    retryAt_ = nowMs() + kRetryMs;
}

}  // namespace

int addGeoclue(Portal& portal) {
    static Geoclue geoclue(portal);
    portal.onAndroid("portal.location", [](const Fields& fields) { geoclue.onLocation(fields); });
    portal.onAndroid("portal.location_stopped", [](const Fields& fields) { geoclue.onStopped(fields); });
    portal.onAndroidReady([] { geoclue.resendStarts(); });
    portal.onKeep([] { geoclue.keep(); }, [] { return geoclue.msUntilRetry(); });
    return 0;
}

}  // namespace pcportal
