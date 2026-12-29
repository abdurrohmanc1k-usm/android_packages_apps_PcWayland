#include "formats.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace pccamera {
namespace {

constexpr uint32_t kUsualRates[] = {60, 50, 30, 25, 24, 20, 15, 10, 5};

uint32_t evenOf(uint32_t value) { return (value + 1) & ~1u; }
uint32_t chromaRowsOf(uint32_t height) { return (height + 1) / 2; }

void copyLuma(const Nv12Frame& frame, uint8_t* out, uint32_t stride) {
    for (uint32_t row = 0; row < frame.height; row++)
        std::memcpy(out + size_t(row) * stride, frame.y + size_t(row) * frame.yStride, frame.width);
}

// NV12: Android's planes as they are, without its strides.
uint32_t nv12StrideOf(uint32_t width) { return evenOf(width); }
uint32_t nv12SizeOf(uint32_t width, uint32_t height) { return evenOf(width) * (height + chromaRowsOf(height)); }
void writeNv12(const Nv12Frame& frame, uint8_t* out, uint32_t stride) {
    copyLuma(frame, out, stride);
    uint8_t* chroma = out + size_t(stride) * frame.height;
    uint32_t pairBytes = evenOf(frame.width);
    for (uint32_t row = 0; row < chromaRowsOf(frame.height); row++)
        std::memcpy(chroma + size_t(row) * stride, frame.uv + size_t(row) * frame.uvStride, pairBytes);
}

// I420: Y, then Cb, then Cr, each chroma plane half as wide.
uint32_t i420StrideOf(uint32_t width) { return evenOf(width); }
uint32_t i420SizeOf(uint32_t width, uint32_t height) { return nv12SizeOf(width, height); }
void writeI420(const Nv12Frame& frame, uint8_t* out, uint32_t stride) {
    copyLuma(frame, out, stride);
    uint32_t chromaStride = stride / 2, rows = chromaRowsOf(frame.height), pairs = (frame.width + 1) / 2;
    uint8_t* cb = out + size_t(stride) * frame.height;
    uint8_t* cr = cb + size_t(chromaStride) * rows;
    for (uint32_t row = 0; row < rows; row++) {
        const uint8_t* source = frame.uv + size_t(row) * frame.uvStride;
        for (uint32_t i = 0; i < pairs; i++) {
            cb[size_t(row) * chromaStride + i] = source[2 * i];
            cr[size_t(row) * chromaStride + i] = source[2 * i + 1];
        }
    }
}

// YUY2: Y0 Cb Y1 Cr per pair of pixels; each chroma row of Android's serves two rows.
uint32_t yuy2StrideOf(uint32_t width) { return evenOf(width) * 2; }
uint32_t yuy2SizeOf(uint32_t width, uint32_t height) { return yuy2StrideOf(width) * height; }
void writeYuy2(const Nv12Frame& frame, uint8_t* out, uint32_t stride) {
    for (uint32_t row = 0; row < frame.height; row++) {
        const uint8_t* luma = frame.y + size_t(row) * frame.yStride;
        const uint8_t* chroma = frame.uv + size_t(row / 2) * frame.uvStride;
        uint8_t* target = out + size_t(row) * stride;
        for (uint32_t x = 0; x < frame.width; x += 2) {
            uint32_t next = std::min(x + 1, frame.width - 1);
            target[2 * x] = luma[x];
            target[2 * x + 1] = chroma[x];
            target[2 * x + 2] = luma[next];
            target[2 * x + 3] = chroma[x + 1];
        }
    }
}

}  // namespace

const std::vector<PixelFormat>& pixelFormats() {
    static const std::vector<PixelFormat> kFormats = {
        {SPA_VIDEO_FORMAT_NV12, nv12StrideOf, nv12SizeOf, writeNv12},
        {SPA_VIDEO_FORMAT_I420, i420StrideOf, i420SizeOf, writeI420},
        {SPA_VIDEO_FORMAT_YUY2, yuy2StrideOf, yuy2SizeOf, writeYuy2},
    };
    return kFormats;
}

const PixelFormat* findPixelFormat(spa_video_format spa) {
    const auto& formats = pixelFormats();
    auto found = std::find_if(formats.begin(), formats.end(), [spa](const PixelFormat& f) { return f.spa == spa; });
    return found == formats.end() ? nullptr : &*found;
}

std::vector<uint32_t> rateChoicesOf(uint32_t maxFps) {
    std::vector<uint32_t> rates = {std::max(maxFps, 1u)};
    for (uint32_t rate : kUsualRates)
        if (rate < rates.front()) rates.push_back(rate);
    return rates;
}

std::vector<uint32_t> parseNumbers(const std::string& json) {
    std::vector<uint32_t> numbers;
    if (json.empty() || json.front() != '[') return numbers;
    const char* p = json.c_str() + 1;
    for (;;) {
        while (*p == ' ' || *p == ',') p++;
        char* end = nullptr;
        unsigned long value = std::strtoul(p, &end, 10);
        if (end == p) break;
        numbers.push_back(uint32_t(std::min(value, 0xfffffffful)));
        p = end;
    }
    return numbers;
}

}  // namespace pccamera
