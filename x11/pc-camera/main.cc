// pc-camera: Android's cameras as PipeWire camera nodes in the container (BRIDGE.md, service "camera"). pc-containerd
// starts it with the session (piece "camera", through the bundle's launcher, which points libpipewire at the bundle's
// modules, plugins and client.conf). It waits for Android on the bridge and for the container's PipeWire, keeps one
// node per camera Android lists, and makes them again whenever either comes back. One poll: the bridge, PipeWire's
// loop and the camera sockets.
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bridge.h"
#include "camera_node.h"
#include "formats.h"
#include "json.h"

using namespace pccamera;
using pcnotify::Bridge;
using pcnotify::Fields;
using pcnotify::JsonObject;

namespace {

constexpr char kService[] = "camera";
// pc-containerd hands it to Diagnostics with the container's other logs (base_logs, PROTOCOL.md).
constexpr char kLogPath[] = "/var/tmp/pc-camera.log";
constexpr off_t kLogMaxBytes = 64 * 1024;
constexpr size_t kMaxCameras = 8;
constexpr size_t kMaxSizes = 16;

std::string textOf(const Fields& fields, const char* key) {
    auto value = fields.find(key);
    return value == fields.end() ? std::string() : value->second;
}

uint64_t numberOf(const Fields& fields, const char* key) { return std::strtoull(textOf(fields, key).c_str(), nullptr, 10); }

int sooner(int a, int b) { return a < 0 ? b : b < 0 || a < b ? a : b; }

// pc-containerd starts the session's pieces with stderr on /dev/null: the messages go to kLogPath. Left alone in a
// terminal.
void openLog() {
    if (isatty(STDERR_FILENO)) return;
    int fd = open(kLogPath, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) return;
    struct stat st;
    bool isLong = fstat(fd, &st) == 0 && st.st_size > kLogMaxBytes;
    [[maybe_unused]] int truncated = isLong ? ftruncate(fd, 0) : 0;
    if (dup2(fd, STDERR_FILENO) >= 0) setvbuf(stderr, nullptr, _IOLBF, 0);
    close(fd);
    time_t now = time(nullptr);
    char stamp[32] = "";
    strftime(stamp, sizeof stamp, "%F %T", localtime(&now));
    std::fprintf(stderr, "pc-camera: started %s (pid %d)\n", stamp, int(getpid()));
}

// One pc-camera per session: a second one would publish every camera twice. The lock goes with the process.
bool holdLock() {
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    std::string path = runtime && *runtime ? std::string(runtime) + "/pc-camera.lock"
                                           : "/tmp/pc-camera-" + std::to_string(getuid()) + ".lock";
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    return fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0;
}

// camera.added: the sizes side by side (widths, heights, rates); a size without its three numbers is dropped.
CameraInfo infoOf(const Fields& fields) {
    CameraInfo info{textOf(fields, "camera"), textOf(fields, "name"), {}};
    std::vector<uint32_t> widths = parseNumbers(textOf(fields, "widths"));
    std::vector<uint32_t> heights = parseNumbers(textOf(fields, "heights"));
    std::vector<uint32_t> rates = parseNumbers(textOf(fields, "rates"));
    for (size_t i = 0; i < widths.size() && i < heights.size() && i < rates.size() && info.sizes.size() < kMaxSizes; i++)
        if (widths[i] && heights[i] && rates[i]) info.sizes.push_back({widths[i], heights[i], rates[i]});
    if (info.name.empty()) info.name = "Android camera " + info.id;
    return info;
}

class Cameras {
public:
    explicit Cameras(pw_loop* loop) : loop_(loop), bridge_([this](const Fields& fields) { onMessage(fields); }) {}

    // Connects when it is time; whatever Android listed goes with its connection.
    void keepBridge() {
        if (readyConnection_ && (!bridge_.isConnected() || readyConnection_ != bridge_.connection())) {
            nodes_.clear();
            readyConnection_ = 0;
        }
        bridge_.keepConnected(JsonObject().text("type", "hello").number("version", 1).raw("services", "[\"camera\"]").line());
    }

    void tick() {
        for (auto& [id, node] : nodes_) node->tick();
    }

    int msUntilWork() const {
        int wait = bridge_.msUntilRetry();
        for (const auto& [id, node] : nodes_) wait = sooner(wait, node->msUntilWork());
        return wait;
    }

    void addPollFds(std::vector<pollfd>& fds, std::vector<std::string>& owners) const {
        fds.push_back({bridge_.fd(), POLLIN, 0});
        owners.emplace_back();
        for (const auto& [id, node] : nodes_) {
            if (node->socketFd() < 0) continue;
            fds.push_back({node->socketFd(), POLLIN, 0});
            owners.push_back(id);
        }
    }

    // `owner` empty: the bridge. A node the bridge removed meanwhile is skipped.
    void onEvents(const std::string& owner, int fd, short revents) {
        if (owner.empty()) return bridge_.onEvents(revents);
        auto found = nodes_.find(owner);
        if (found != nodes_.end() && found->second->socketFd() == fd) found->second->onSocketEvents(revents);
    }

private:
    void onMessage(const Fields& fields) {
        using Handler = void (Cameras::*)(const Fields&);
        static const std::map<std::string, Handler> kHandlers = {
            {"hello", &Cameras::onHello},
            {"camera.added", &Cameras::onAdded},
            {"camera.removed", &Cameras::onRemoved},
            {"camera.started", &Cameras::onStarted},
            {"camera.failed", &Cameras::onFailed},
        };
        auto handler = kHandlers.find(textOf(fields, "type"));
        if (handler != kHandlers.end()) (this->*handler->second)(fields);
    }

    // Android lists its cameras after its hello.
    void onHello(const Fields& fields) {
        if (textOf(fields, "services").find(std::string("\"") + kService + "\"") == std::string::npos) return;
        nodes_.clear();
        readyConnection_ = bridge_.connection();
    }

    bool isReady() const { return readyConnection_ && readyConnection_ == bridge_.connection(); }

    // A camera listed again with the same sizes keeps its node (and its consumers).
    void onAdded(const Fields& fields) {
        CameraInfo info = infoOf(fields);
        if (!isReady() || info.id.empty() || info.sizes.empty()) return;
        auto found = nodes_.find(info.id);
        if (found != nodes_.end() && found->second->info() == info) return;
        if (found == nodes_.end() && nodes_.size() >= kMaxCameras) return;
        nodes_.erase(info.id);
        std::string id = info.id;
        nodes_[id] = std::make_unique<CameraNode>(loop_, std::move(info), [this](const std::string& line) { return bridge_.send(line); });
    }

    void onRemoved(const Fields& fields) { nodes_.erase(textOf(fields, "camera")); }

    void onStarted(const Fields& fields) {
        int socket = bridge_.takeLineFd(0);
        auto found = nodes_.find(textOf(fields, "camera"));
        if (found != nodes_.end()) return found->second->onStarted(numberOf(fields, "stream"), socket);
        if (socket >= 0) close(socket);
    }

    void onFailed(const Fields& fields) {
        auto found = nodes_.find(textOf(fields, "camera"));
        if (found != nodes_.end()) found->second->onFailed(numberOf(fields, "stream"));
    }

    pw_loop* loop_;
    Bridge bridge_;
    uint64_t readyConnection_ = 0;
    std::map<std::string, std::unique_ptr<CameraNode>> nodes_;
};

}  // namespace

int main(int argc, char** argv) {
    signal(SIGPIPE, SIG_IGN);
    openLog();
    if (!holdLock()) return 0;
    pw_init(&argc, &argv);
    pw_loop* loop = pw_loop_new(nullptr);
    if (!loop) {
        std::fprintf(stderr, "pc-camera: no PipeWire loop\n");
        return 1;
    }
    {
        Cameras cameras(loop);
        pw_loop_enter(loop);
        for (;;) {
            cameras.keepBridge();
            cameras.tick();
            std::vector<pollfd> fds = {{pw_loop_get_fd(loop), POLLIN, 0}};
            std::vector<std::string> owners = {std::string()};
            cameras.addPollFds(fds, owners);
            if (poll(fds.data(), nfds_t(fds.size()), cameras.msUntilWork()) < 0 && errno != EINTR) break;
            if (fds[0].revents) pw_loop_iterate(loop, 0);
            for (size_t i = 1; i < fds.size(); i++)
                if (fds[i].revents && fds[i].fd >= 0) cameras.onEvents(owners[i], fds[i].fd, fds[i].revents);
        }
        pw_loop_leave(loop);
    }
    pw_loop_destroy(loop);
    pw_deinit();
    return 1;
}
