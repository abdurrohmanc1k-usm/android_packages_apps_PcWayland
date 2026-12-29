#include "android/camera.h"

#include <log/log.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "android/screencast.h"

namespace pcwl {
namespace {

constexpr char kClassName[] = "org/lineageos/pcwayland/CameraNative";

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return uint32_t(a) | uint32_t(b) << 8 | uint32_t(c) << 16 | uint32_t(d) << 24;
}
constexpr uint32_t kDrmNv12 = fourcc('N', 'V', '1', '2');
constexpr uint32_t kNv12Planes = 2;

// The NV12 layout of a frame: the Y plane and the CbCr plane, both with an even stride, one after the other.
// CameraSession's frameBytesOf and x11/pc-camera follow it.
uint32_t strideOf(uint32_t width) { return (width + 1) & ~1u; }
uint32_t chromaRowsOf(uint32_t height) { return (height + 1) / 2; }

// A buffer of the stream's pool, once, before its first frame: its memfd rides on the message.
jboolean nativeSendBuffer(JNIEnv*, jclass, jint socket, jint slot, jint fd, jint width, jint height) {
    if (width <= 0 || height <= 0 || fd < 0) return false;
    uint32_t stride = strideOf(uint32_t(width));
    CastMessage message{};
    message.type = kCastMessageBuffer;
    message.slot = uint32_t(slot);
    message.width = uint32_t(width);
    message.height = uint32_t(height);
    message.format = kDrmNv12;
    message.planes = kNv12Planes;
    message.strides[0] = stride;
    message.strides[1] = stride;
    message.offsets[1] = stride * uint32_t(height);
    int fds[1] = {fd};
    return sendCastMessage(socket, message, fds, 1);
}

struct Plane {
    const uint8_t* data;
    size_t size;
};

Plane planeOf(JNIEnv* env, jobject buffer) {
    auto* data = buffer ? static_cast<const uint8_t*>(env->GetDirectBufferAddress(buffer)) : nullptr;
    jlong size = data ? env->GetDirectBufferCapacity(buffer) : 0;
    return {data, size > 0 ? size_t(size) : 0};
}

// Image planes (YUV_420_888: any row and pixel strides) into the tight NV12 at `target`. The chroma planes of
// most cameras already are NV12 (pixel stride 2, Cr one byte after Cb): their rows are copied whole.
jboolean nativeCopyNv12(JNIEnv* env, jclass, jlong target, jint capacity, jobject yBuffer, jint yRowStride, jobject uBuffer,
                        jobject vBuffer, jint uvRowStride, jint uvPixelStride, jint width, jint height) {
    Plane y = planeOf(env, yBuffer), u = planeOf(env, uBuffer), v = planeOf(env, vBuffer);
    if (!target || !y.data || !u.data || !v.data || width <= 0 || height <= 0 || yRowStride < width || uvPixelStride < 1 ||
        uvRowStride < 1)
        return false;
    size_t w = size_t(width), h = size_t(height), stride = strideOf(uint32_t(width)), rows = chromaRowsOf(uint32_t(height));
    size_t pairs = (w + 1) / 2, yStride = size_t(yRowStride), uvStride = size_t(uvRowStride), step = size_t(uvPixelStride);
    size_t chromaLast = (rows - 1) * uvStride + (pairs - 1) * step;
    bool isInside = capacity > 0 && size_t(capacity) >= stride * (h + rows) && (h - 1) * yStride + w <= y.size &&
                    chromaLast < u.size && chromaLast < v.size;
    if (!isInside) {
        ALOGW("camera: a frame's planes do not fit (%dx%d)", width, height);
        return false;
    }
    auto* out = reinterpret_cast<uint8_t*>(target);
    for (size_t row = 0; row < h; row++) std::memcpy(out + row * stride, y.data + row * yStride, w);
    uint8_t* chroma = out + stride * h;
    bool isNv12 = step == 2 && v.data == u.data + 1;
    for (size_t row = 0; row < rows; row++) {
        const uint8_t* cb = u.data + row * uvStride;
        const uint8_t* cr = v.data + row * uvStride;
        uint8_t* pair = chroma + row * stride;
        if (isNv12) {
            // Up to the last Cb, which is inside the Cb plane; the last Cr comes from its own.
            std::memcpy(pair, cb, pairs * 2 - 1);
            pair[pairs * 2 - 1] = cr[(pairs - 1) * 2];
            continue;
        }
        for (size_t i = 0; i < pairs; i++) {
            pair[2 * i] = cb[i * step];
            pair[2 * i + 1] = cr[i * step];
        }
    }
    return true;
}

const JNINativeMethod kMethods[] = {
    {"nativeSendBuffer", "(IIIII)Z", reinterpret_cast<void*>(nativeSendBuffer)},
    {"nativeCopyNv12", "(JILjava/nio/ByteBuffer;ILjava/nio/ByteBuffer;Ljava/nio/ByteBuffer;IIII)Z",
     reinterpret_cast<void*>(nativeCopyNv12)},
};

}  // namespace

bool registerCamera(JNIEnv* env) {
    jclass local = env->FindClass(kClassName);
    if (!local) {
        env->ExceptionClear();
        return false;
    }
    bool isRegistered = env->RegisterNatives(local, kMethods, jint(sizeof kMethods / sizeof kMethods[0])) == 0;
    if (!isRegistered) env->ExceptionClear();
    env->DeleteLocalRef(local);
    return isRegistered;
}

}  // namespace pcwl
