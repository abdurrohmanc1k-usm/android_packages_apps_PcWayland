// One of Android's cameras as a PipeWire node: a Video/Source stream with media.role=Camera (what xdg-desktop-portal's
// Camera portal, browsers, OBS and GStreamer's pipewiresrc look for), offering the camera's sizes in NV12, I420 and
// YUY2. The camera opens in Android only while a consumer streams the node (camera.start, BRIDGE.md, service
// "camera") and closes when it stops; Android's frames come on the camera socket and are copied into the stream's
// buffers in the format the consumer took.
#pragma once

#include <pipewire/pipewire.h>
#include <spa/param/video/raw.h>
#include <spa/pod/builder.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "cast_socket.h"

namespace pccamera {

struct CameraSize {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t maxFps = 0;
    bool operator==(const CameraSize&) const = default;
};

// camera.added: Android's id, the name the apps show, and the sizes (the preferred one first).
struct CameraInfo {
    std::string id;
    std::string name;
    std::vector<CameraSize> sizes;
    bool operator==(const CameraInfo&) const = default;
};

// What the consumer took.
struct Negotiated {
    spa_video_format format = SPA_VIDEO_FORMAT_UNKNOWN;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t fps = 0;
    bool operator==(const Negotiated&) const = default;
};

class CameraNode {
public:
    // A line for Android; false when the bridge is gone.
    using Sender = std::function<bool(const std::string& line)>;

    CameraNode(pw_loop* loop, CameraInfo info, Sender send);
    ~CameraNode();
    CameraNode(const CameraNode&) = delete;
    CameraNode& operator=(const CameraNode&) = delete;

    const CameraInfo& info() const { return info_; }

    // Android's answers to camera.start; the socket becomes the node's (or is closed when the stream is stale).
    void onStarted(uint64_t stream, int socket);
    void onFailed(uint64_t stream);

    // The main loop's share: the camera socket (-1 when none) and a stream to make again after PipeWire went away.
    int socketFd() const { return socket_; }
    void onSocketEvents(short revents);
    void tick();
    int msUntilWork() const;

    // pw_stream's events (static trampolines in camera_node.cc).
    void onStateChanged(pw_stream_state state, const char* error);
    void onParamChanged(uint32_t id, const spa_pod* param);
    void onProcess();

private:
    struct Slot {
        void* map = nullptr;
        size_t size = 0;
        pccast::Message info{};
    };

    void createStream();
    void destroyStream();
    std::vector<const spa_pod*> buildFormats(spa_pod_builder* builder) const;
    void announceBuffers();
    void syncCamera();
    void startCamera();
    void stopCamera();
    void closeSocket();
    void onBuffer(const pccast::Message& message, std::vector<int>& fds);
    void onFrame(const pccast::Message& message);
    bool isUsable(const Slot& slot) const;
    void deliver(pw_buffer* buffer, const Slot& slot);
    void release(uint32_t slot);

    pw_loop* loop_;
    CameraInfo info_;
    Sender send_;
    pw_stream* stream_ = nullptr;
    pw_stream_state state_ = PW_STREAM_STATE_UNCONNECTED;
    bool isConnected_ = false;
    uint64_t retryAtMs_ = 0;  // 0: no stream to make
    std::optional<Negotiated> negotiated_;
    uint64_t activeStream_ = 0;      // the camera.start Android serves now (0: none)
    std::optional<Negotiated> asked_;  // what that start asked for
    // Android ended or refused the camera for what the consumer streams now: it is not asked again until the
    // consumer stops, or takes another format (the Stop of Android's notification holds).
    bool isHeld_ = false;
    int socket_ = -1;
    std::map<uint32_t, Slot> slots_;
    std::optional<uint32_t> pending_;  // the newest frame, until process() takes it
    uint64_t pendingSequence_ = 0;
    uint64_t pendingTimeNs_ = 0;
};

}  // namespace pccamera
