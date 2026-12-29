// pc-camera's plain logic: the pixel formats it offers and how an Android frame (NV12) is written in each, the
// frame rates it offers, and the numbers of Android's lines. No PipeWire stream, no bridge.
#pragma once

#include <spa/param/video/raw.h>

#include <cstdint>
#include <string>
#include <vector>

namespace pccamera {

// One of Android's frames (BRIDGE.md, "The camera socket"): NV12, the Y plane and the interleaved CbCr plane, each
// with its stride. The CbCr plane has (height + 1) / 2 rows of (width + 1) / 2 pairs.
struct Nv12Frame {
    const uint8_t* y;
    const uint8_t* uv;
    uint32_t yStride;
    uint32_t uvStride;
    uint32_t width;
    uint32_t height;
};

// A format offered to the consumers: the stride and the size of a frame, and how Android's frame is written in it.
// Every plane goes in one block, one after the other (the layout of a V4L2 camera's single-plane formats).
struct PixelFormat {
    spa_video_format spa;
    uint32_t (*strideOf)(uint32_t width);
    uint32_t (*sizeOf)(uint32_t width, uint32_t height);
    void (*write)(const Nv12Frame& frame, uint8_t* out, uint32_t stride);
};

// NV12 first (Android's own, a copy), then I420 and YUY2 for consumers that take only those.
const std::vector<PixelFormat>& pixelFormats();
const PixelFormat* findPixelFormat(spa_video_format spa);

// The rates offered for a size whose fastest is `maxFps`: that one first, then the usual ones below it.
std::vector<uint32_t> rateChoicesOf(uint32_t maxFps);

// A JSON array of numbers as Android writes it ("[1280,640]"); what is not a number ends it.
std::vector<uint32_t> parseNumbers(const std::string& json);

}  // namespace pccamera
