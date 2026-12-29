#include "camera_node.h"

#include <spa/buffer/meta.h>
#include <spa/param/buffers.h>
#include <spa/param/video/format-utils.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include "bridge.h"
#include "formats.h"
#include "json.h"

namespace pccamera {
namespace {

using pcnotify::JsonObject;
using pcnotify::nowMs;

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return uint32_t(a) | uint32_t(b) << 8 | uint32_t(c) << 16 | uint32_t(d) << 24;
}

// Android's frames (BRIDGE.md, "The camera socket"): NV12 in one memfd, Y then CbCr.
constexpr uint32_t kDrmNv12 = fourcc('N', 'V', '1', '2');
constexpr uint32_t kAndroidPlanes = 2;
constexpr size_t kMaxSlots = 8;
// PipeWire went away (or is not up yet, the session starts it after this piece): the stream is made again.
constexpr uint64_t kRetryMs = 2000;
constexpr size_t kFormatsBytes = 32 * 1024;

uint64_t lastStream = 0;

CameraNode& nodeOf(void* data) { return *static_cast<CameraNode*>(data); }

void onStateChangedEvent(void* data, pw_stream_state, pw_stream_state state, const char* error) {
    nodeOf(data).onStateChanged(state, error);
}
void onParamChangedEvent(void* data, uint32_t id, const spa_pod* param) { nodeOf(data).onParamChanged(id, param); }
void onProcessEvent(void* data) { nodeOf(data).onProcess(); }

pw_stream_events makeStreamEvents() {
    pw_stream_events events{};
    events.version = PW_VERSION_STREAM_EVENTS;
    events.state_changed = onStateChangedEvent;
    events.param_changed = onParamChangedEvent;
    events.process = onProcessEvent;
    return events;
}
const pw_stream_events kStreamEvents = makeStreamEvents();

// The node's name: Android's camera id with only the characters a PipeWire name keeps readable.
std::string nodeNameOf(const std::string& id) {
    std::string name = "pc-camera.";
    for (char c : id) name += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') ? c : '_';
    return name;
}

// One size in one pixel format, its rates an enumeration with the fastest as the default.
const spa_pod* buildFormat(spa_pod_builder* builder, spa_video_format format, const CameraSize& size) {
    spa_rectangle rectangle = SPA_RECTANGLE(size.width, size.height);
    std::vector<uint32_t> rates = rateChoicesOf(size.maxFps);
    spa_pod_frame object, choice;
    spa_pod_builder_push_object(builder, &object, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
    spa_pod_builder_add(builder, SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video), SPA_FORMAT_mediaSubtype,
                        SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw), SPA_FORMAT_VIDEO_format, SPA_POD_Id(format),
                        SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&rectangle), 0);
    spa_pod_builder_prop(builder, SPA_FORMAT_VIDEO_framerate, 0);
    spa_pod_builder_push_choice(builder, &choice, SPA_CHOICE_Enum, 0);
    spa_pod_builder_fraction(builder, rates.front(), 1);
    for (uint32_t rate : rates) spa_pod_builder_fraction(builder, rate, 1);
    spa_pod_builder_pop(builder, &choice);
    return static_cast<const spa_pod*>(spa_pod_builder_pop(builder, &object));
}

uint32_t chromaRowsOf(uint32_t height) { return (height + 1) / 2; }

}  // namespace

CameraNode::CameraNode(pw_loop* loop, CameraInfo info, Sender send)
    : loop_(loop), info_(std::move(info)), send_(std::move(send)) {
    createStream();
}

CameraNode::~CameraNode() { destroyStream(); }

// ---- the stream ---------------------------------------------------------------------------------

std::vector<const spa_pod*> CameraNode::buildFormats(spa_pod_builder* builder) const {
    std::vector<const spa_pod*> formats;
    for (const CameraSize& size : info_.sizes)
        for (const PixelFormat& format : pixelFormats())
            if (const spa_pod* pod = buildFormat(builder, format.spa, size)) formats.push_back(pod);
    return formats;
}

void CameraNode::createStream() {
    retryAtMs_ = 0;
    pw_properties* props = pw_properties_new(PW_KEY_MEDIA_CLASS, "Video/Source", PW_KEY_MEDIA_ROLE, "Camera",
                                             PW_KEY_NODE_NAME, nodeNameOf(info_.id).c_str(), PW_KEY_NODE_DESCRIPTION,
                                             info_.name.c_str(), PW_KEY_NODE_NICK, info_.name.c_str(), nullptr);
    stream_ = pw_stream_new_simple(loop_, "pc-camera", props, &kStreamEvents, this);
    if (!stream_) {
        retryAtMs_ = nowMs() + kRetryMs;
        return;
    }
    std::vector<uint8_t> storage(kFormatsBytes);
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage.data(), uint32_t(storage.size()));
    std::vector<const spa_pod*> formats = buildFormats(&builder);
    auto flags = pw_stream_flags(PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS);
    int r = pw_stream_connect(stream_, PW_DIRECTION_OUTPUT, PW_ID_ANY, flags, formats.data(), uint32_t(formats.size()));
    if (r < 0) {
        std::fprintf(stderr, "pc-camera: %s: cannot connect to PipeWire (%s)\n", info_.id.c_str(), std::strerror(-r));
        destroyStream();
        retryAtMs_ = nowMs() + kRetryMs;
        return;
    }
    isConnected_ = true;
}

void CameraNode::destroyStream() {
    stopCamera();
    if (stream_) pw_stream_destroy(stream_);
    stream_ = nullptr;
    isConnected_ = false;
    state_ = PW_STREAM_STATE_UNCONNECTED;
    negotiated_.reset();
    isHeld_ = false;
}

// Outside the stream's own events: a stream is not destroyed from them.
void CameraNode::tick() {
    if (!retryAtMs_ || nowMs() < retryAtMs_) return;
    destroyStream();
    createStream();
}

int CameraNode::msUntilWork() const {
    if (!retryAtMs_) return -1;
    uint64_t now = nowMs();
    return retryAtMs_ > now ? int(retryAtMs_ - now) : 0;
}

void CameraNode::onStateChanged(pw_stream_state state, const char* error) {
    bool wasStreaming = state_ == PW_STREAM_STATE_STREAMING;
    state_ = state;
    if (state == PW_STREAM_STATE_ERROR) std::fprintf(stderr, "pc-camera: %s: %s\n", info_.id.c_str(), error ? error : "stream error");
    bool isLost = state == PW_STREAM_STATE_ERROR || (state == PW_STREAM_STATE_UNCONNECTED && isConnected_);
    if (isLost && !retryAtMs_) retryAtMs_ = nowMs() + kRetryMs;
    // The consumer stopped: the next one is asked about again.
    if (wasStreaming && state != PW_STREAM_STATE_STREAMING) isHeld_ = false;
    syncCamera();
}

void CameraNode::onParamChanged(uint32_t id, const spa_pod* param) {
    if (id != SPA_PARAM_Format) return;
    std::optional<Negotiated> next;
    spa_video_info_raw raw{};
    if (param && spa_format_video_raw_parse(param, &raw) >= 0 && findPixelFormat(raw.format)) {
        auto size = std::find_if(info_.sizes.begin(), info_.sizes.end(), [&raw](const CameraSize& s) {
            return s.width == raw.size.width && s.height == raw.size.height;
        });
        uint32_t maxFps = size == info_.sizes.end() ? 30 : size->maxFps;
        bool hasRate = raw.framerate.num > 0 && raw.framerate.denom > 0;
        uint32_t fps = hasRate ? std::max(1u, raw.framerate.num / raw.framerate.denom) : maxFps;
        next = Negotiated{raw.format, raw.size.width, raw.size.height, std::min(fps, std::max(maxFps, 1u))};
    }
    if (next != negotiated_) isHeld_ = false;
    negotiated_ = next;
    announceBuffers();
    syncCamera();
}

// The stream allocates and maps its own buffers (MemFd, or plain memory): each frame is written into one.
void CameraNode::announceBuffers() {
    const PixelFormat* format = negotiated_ ? findPixelFormat(negotiated_->format) : nullptr;
    if (!format || !stream_) return;
    uint32_t stride = format->strideOf(negotiated_->width);
    uint32_t size = format->sizeOf(negotiated_->width, negotiated_->height);
    uint8_t storage[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof storage);
    const spa_pod* params[] = {
        static_cast<const spa_pod*>(spa_pod_builder_add_object(
            &builder, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers, SPA_PARAM_BUFFERS_buffers,
            SPA_POD_CHOICE_RANGE_Int(4, 2, 8), SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1), SPA_PARAM_BUFFERS_size,
            SPA_POD_Int(int(size)), SPA_PARAM_BUFFERS_stride, SPA_POD_Int(int(stride)), SPA_PARAM_BUFFERS_dataType,
            SPA_POD_CHOICE_FLAGS_Int(int((1u << SPA_DATA_MemFd) | (1u << SPA_DATA_MemPtr))))),
        static_cast<const spa_pod*>(spa_pod_builder_add_object(
            &builder, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta, SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
            SPA_PARAM_META_size, SPA_POD_Int(int(sizeof(spa_meta_header))))),
    };
    pw_stream_update_params(stream_, params, 2);
}

// ---- the camera in Android ----------------------------------------------------------------------

// Open while a consumer streams in a format Android was asked for; anything else closes it.
void CameraNode::syncCamera() {
    bool isWanted = state_ == PW_STREAM_STATE_STREAMING && negotiated_ && !isHeld_;
    if (activeStream_ && (!isWanted || asked_ != negotiated_)) stopCamera();
    if (isWanted && !activeStream_) startCamera();
}

void CameraNode::startCamera() {
    activeStream_ = ++lastStream;
    asked_ = negotiated_;
    JsonObject line;
    line.text("type", "camera.start").text("camera", info_.id).number("stream", int64_t(activeStream_));
    line.number("width", negotiated_->width).number("height", negotiated_->height).number("fps", negotiated_->fps);
    if (send_(line.line())) return;
    activeStream_ = 0;
    asked_.reset();
}

void CameraNode::stopCamera() {
    if (!activeStream_) return closeSocket();
    send_(JsonObject().text("type", "camera.stop").number("stream", int64_t(activeStream_)).line());
    activeStream_ = 0;
    asked_.reset();
    closeSocket();
}

void CameraNode::closeSocket() {
    if (socket_ >= 0) close(socket_);
    socket_ = -1;
    for (auto& [id, slot] : slots_)
        if (slot.map) munmap(slot.map, slot.size);
    slots_.clear();
    pending_.reset();
}

void CameraNode::onStarted(uint64_t stream, int socket) {
    if (stream != activeStream_ || socket_ >= 0) {
        if (socket >= 0) close(socket);
        return;
    }
    socket_ = socket;
}

// Refused (the person said no), busy or gone: nothing until the consumer starts again.
void CameraNode::onFailed(uint64_t stream) {
    if (stream != activeStream_) return;
    std::fprintf(stderr, "pc-camera: %s: Android did not open the camera\n", info_.id.c_str());
    activeStream_ = 0;
    asked_.reset();
    isHeld_ = true;
    closeSocket();
}

// ---- the camera socket --------------------------------------------------------------------------

void CameraNode::onSocketEvents(short revents) {
    pccast::Message message;
    std::vector<int> fds;
    while (socket_ >= 0) {
        int r = pccast::receiveMessage(socket_, message, fds);
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && !(revents & (POLLHUP | POLLERR))) break;
        if (r <= 0) {
            // Android closed the camera (its Stop, the camera unplugged or taken, the end of the connection).
            activeStream_ = 0;
            asked_.reset();
            isHeld_ = true;
            return closeSocket();
        }
        if (message.type == pccast::kMessageBuffer) onBuffer(message, fds);
        if (message.type == pccast::kMessageFrame) onFrame(message);
        for (int fd : fds)
            if (fd >= 0) close(fd);
    }
}

// The memfd is mapped for good (the mapping outlives its fd); the planes must lie inside it.
void CameraNode::onBuffer(const pccast::Message& message, std::vector<int>& fds) {
    uint32_t width = message.width, height = message.height;
    bool isShaped = message.format == kDrmNv12 && message.planes == kAndroidPlanes && !fds.empty() && asked_ &&
                    width == asked_->width && height == asked_->height && message.strides[0] >= width &&
                    message.strides[1] >= ((width + 1) & ~1u);
    off_t end = isShaped ? lseek(fds[0], 0, SEEK_END) : 0;
    uint64_t lumaEnd = uint64_t(message.offsets[0]) + uint64_t(message.strides[0]) * height;
    uint64_t chromaEnd = uint64_t(message.offsets[1]) + uint64_t(message.strides[1]) * chromaRowsOf(height);
    bool isValid = isShaped && end > 0 && lumaEnd <= uint64_t(end) && chromaEnd <= uint64_t(end) &&
                   slots_.size() < kMaxSlots && !slots_.count(message.slot);
    void* map = isValid ? mmap(nullptr, size_t(end), PROT_READ, MAP_SHARED, fds[0], 0) : MAP_FAILED;
    if (map == MAP_FAILED) {
        std::fprintf(stderr, "pc-camera: %s: buffer %u refused\n", info_.id.c_str(), message.slot);
        return;
    }
    slots_[message.slot] = Slot{map, size_t(end), message};
}

// Only the newest frame waits: an older one that process() did not take yet goes back to Android.
void CameraNode::onFrame(const pccast::Message& message) {
    if (!slots_.count(message.slot)) return release(message.slot);
    if (pending_) release(*pending_);
    pending_ = message.slot;
    pendingSequence_ = message.sequence;
    pendingTimeNs_ = message.timeNs;
    if (stream_ && state_ == PW_STREAM_STATE_STREAMING) pw_stream_trigger_process(stream_);
}

void CameraNode::release(uint32_t slot) {
    if (socket_ >= 0 && !pccast::sendRelease(socket_, slot)) std::fprintf(stderr, "pc-camera: %s: release lost\n", info_.id.c_str());
}

bool CameraNode::isUsable(const Slot& slot) const {
    return negotiated_ && slot.info.width == negotiated_->width && slot.info.height == negotiated_->height;
}

// With no free buffer the frame waits for the next one (which replaces it).
void CameraNode::onProcess() {
    if (!pending_ || !stream_) return;
    auto found = slots_.find(*pending_);
    if (found == slots_.end() || !isUsable(found->second)) {
        release(*pending_);
        pending_.reset();
        return;
    }
    pw_buffer* buffer = pw_stream_dequeue_buffer(stream_);
    if (!buffer) return;
    deliver(buffer, found->second);
    pw_stream_queue_buffer(stream_, buffer);
    release(*pending_);
    pending_.reset();
}

void CameraNode::deliver(pw_buffer* buffer, const Slot& slot) {
    const PixelFormat* format = findPixelFormat(negotiated_->format);
    spa_data& data = buffer->buffer->datas[0];
    uint32_t stride = format->strideOf(negotiated_->width);
    uint32_t size = format->sizeOf(negotiated_->width, negotiated_->height);
    bool isRoomy = data.data && data.maxsize >= size;
    const auto* base = static_cast<const uint8_t*>(slot.map);
    Nv12Frame frame{base + slot.info.offsets[0], base + slot.info.offsets[1], slot.info.strides[0], slot.info.strides[1],
                    slot.info.width, slot.info.height};
    if (isRoomy) format->write(frame, static_cast<uint8_t*>(data.data), stride);
    data.chunk->offset = 0;
    data.chunk->stride = int32_t(stride);
    data.chunk->size = isRoomy ? size : 0;
    data.chunk->flags = isRoomy ? SPA_CHUNK_FLAG_NONE : SPA_CHUNK_FLAG_CORRUPTED;
    auto* header = static_cast<spa_meta_header*>(spa_buffer_find_meta_data(buffer->buffer, SPA_META_Header, sizeof(spa_meta_header)));
    if (!header) return;
    header->flags = 0;
    header->offset = 0;
    header->pts = int64_t(pendingTimeNs_);
    header->dts_offset = 0;
    header->seq = pendingSequence_;
}

}  // namespace pccamera
