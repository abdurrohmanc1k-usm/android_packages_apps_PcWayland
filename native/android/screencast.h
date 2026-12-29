// JNI for org.lineageos.pcwayland.ScreenCastNative: the Android end of a screen cast's socket (BRIDGE.md, "The
// cast socket"). ScreenCastSession calls it on its own threads; nothing here touches the compositor. The camera
// socket (camera.cc) speaks the same messages.
#pragma once

#include <jni.h>

#include <cstdint>

namespace pcwl {

// x11/pc-screencast/cast_socket.h, the container's side: the same 80 bytes, the same numbers.
constexpr uint32_t kCastMessageBuffer = 1;
constexpr uint32_t kCastMessageFrame = 2;
constexpr uint32_t kCastMessageRelease = 3;
constexpr uint32_t kCastMessageClear = 4;
constexpr uint32_t kCastMaxPlanes = 4;

struct CastMessage {
    uint32_t type;
    uint32_t slot;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t planes;
    uint64_t modifier;
    uint32_t strides[kCastMaxPlanes];
    uint32_t offsets[kCastMaxPlanes];
    uint64_t sequence;
    uint64_t timeNs;
};
static_assert(sizeof(CastMessage) == 80, "the cast socket's message is 80 bytes on both sides");

// One message, with `count` fds (at most kCastMaxPlanes) as SCM_RIGHTS; false when the socket is gone.
bool sendCastMessage(int socket, const CastMessage& message, const int* fds, uint32_t count);

// Registers ScreenCastNative's methods; false when the class is not there (the compositor runs without casts).
bool registerScreenCast(JNIEnv* env);

}  // namespace pcwl
