#pragma once
// GarlyFG - image containers used by every backend.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gfg {

// 8-bit RGBA image, tightly packed, row-major, top-down.
struct ImageRGBA8 {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;  // width * height * 4

    ImageRGBA8() = default;
    ImageRGBA8(int w, int h) { resize(w, h); }

    void resize(int w, int h) {
        width = w;
        height = h;
        pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0);
    }
    bool empty() const { return width <= 0 || height <= 0; }
    size_t byteSize() const { return pixels.size(); }

    uint8_t* row(int y) { return pixels.data() + static_cast<size_t>(y) * width * 4; }
    const uint8_t* row(int y) const { return pixels.data() + static_cast<size_t>(y) * width * 4; }
    uint8_t* at(int x, int y) { return row(y) + static_cast<size_t>(x) * 4; }
    const uint8_t* at(int x, int y) const { return row(y) + static_cast<size_t>(x) * 4; }
};

// Single channel float image (luma pyramids, debug buffers).
struct ImageF32 {
    int width = 0;
    int height = 0;
    std::vector<float> data;

    void resize(int w, int h) {
        width = w;
        height = h;
        data.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0.0f);
    }
    float* row(int y) { return data.data() + static_cast<size_t>(y) * width; }
    const float* row(int y) const { return data.data() + static_cast<size_t>(y) * width; }
    float& at(int x, int y) { return data[static_cast<size_t>(y) * width + x]; }
    float at(int x, int y) const { return data[static_cast<size_t>(y) * width + x]; }
    float clamped(int x, int y) const {
        x = std::clamp(x, 0, width - 1);
        y = std::clamp(y, 0, height - 1);
        return data[static_cast<size_t>(y) * width + x];
    }
    // Bilinear sample, pixel centers at integer coordinates, clamp-to-edge.
    float bilinear(float x, float y) const;
};

class ThreadPool;

// Rec.709 luma of an sRGB-encoded image, normalized to [0, 1].
void toLuma(const ImageRGBA8& src, ImageF32& dst, ThreadPool* pool = nullptr);
// 2x2 box downsample, dst size = max(1, floor(src / 2)).
void downsample2x(const ImageF32& src, ImageF32& dst);
// Area-average resize (used for terminal previews / thumbnails).
ImageRGBA8 resizeBox(const ImageRGBA8& src, int dstW, int dstH);
// Linear blend a*(1-t) + b*t (baseline for quality comparisons).
void blendImages(const ImageRGBA8& a, const ImageRGBA8& b, float t, ImageRGBA8& out);

}  // namespace gfg
