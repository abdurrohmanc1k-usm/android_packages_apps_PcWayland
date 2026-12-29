// JNI for org.lineageos.pcwayland.CameraNative: a Linux app's camera stream (BRIDGE.md, "The camera socket"). Camera2's
// YUV_420_888 images are copied into memfds as NV12 and announced on the camera socket, whose frames and releases go
// through ScreenCastNative's methods. CameraSession calls it on its own thread; nothing here touches the compositor.
#pragma once

#include <jni.h>

namespace pcwl {

// Registers CameraNative's methods; false when the class is not there (the compositor runs without cameras).
bool registerCamera(JNIEnv* env);

}  // namespace pcwl
