#include "garlyfg/image.hpp"

#include <cmath>

#include "garlyfg/thread_pool.hpp"

namespace gfg {

float ImageF32::bilinear(float x, float y) const {
    x = std::clamp(x, 0.0f, static_cast<float>(width - 1));
    y = std::clamp(y, 0.0f, static_cast<float>(height - 1));
    const int x0 = static_cast<int>(x);
    const int y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, width - 1);
    const int y1 = std::min(y0 + 1, height - 1);
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);
    const float* r0 = row(y0);
    const float* r1 = row(y1);
    const float a = r0[x0] + (r0[x1] - r0[x0]) * fx;
    const float b = r1[x0] + (r1[x1] - r1[x0]) * fx;
    return a + (b - a) * fy;
}

void toLuma(const ImageRGBA8& src, ImageF32& dst, ThreadPool* pool) {
    if (dst.width != src.width || dst.height != src.height) dst.resize(src.width, src.height);
    constexpr float kR = 0.2126f / 255.0f, kG = 0.7152f / 255.0f, kB = 0.0722f / 255.0f;
    auto rows = [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const uint8_t* s = src.row(y);
            float* d = dst.row(y);
            for (int x = 0; x < src.width; ++x, s += 4) d[x] = kR * s[0] + kG * s[1] + kB * s[2];
        }
    };
    if (pool) pool->parallelFor(src.height, rows, 16);
    else rows(0, src.height);
}

void downsample2x(const ImageF32& src, ImageF32& dst) {
    const int w = std::max(1, src.width / 2);
    const int h = std::max(1, src.height / 2);
    if (dst.width != w || dst.height != h) dst.resize(w, h);
    for (int y = 0; y < h; ++y) {
        const int sy0 = std::min(2 * y, src.height - 1);
        const int sy1 = std::min(2 * y + 1, src.height - 1);
        const float* r0 = src.row(sy0);
        const float* r1 = src.row(sy1);
        float* d = dst.row(y);
        for (int x = 0; x < w; ++x) {
            const int sx0 = std::min(2 * x, src.width - 1);
            const int sx1 = std::min(2 * x + 1, src.width - 1);
            d[x] = 0.25f * (r0[sx0] + r0[sx1] + r1[sx0] + r1[sx1]);
        }
    }
}

ImageRGBA8 resizeBox(const ImageRGBA8& src, int dstW, int dstH) {
    ImageRGBA8 dst(std::max(1, dstW), std::max(1, dstH));
    if (src.empty()) return dst;
    const double sx = static_cast<double>(src.width) / dst.width;
    const double sy = static_cast<double>(src.height) / dst.height;
    for (int y = 0; y < dst.height; ++y) {
        const int y0 = static_cast<int>(y * sy);
        const int y1 = std::max(y0 + 1, std::min(src.height, static_cast<int>((y + 1) * sy)));
        for (int x = 0; x < dst.width; ++x) {
            const int x0 = static_cast<int>(x * sx);
            const int x1 = std::max(x0 + 1, std::min(src.width, static_cast<int>((x + 1) * sx)));
            uint32_t acc[4] = {0, 0, 0, 0};
            // Sample at most 4x4 points per output pixel to keep previews cheap.
            const int stepY = std::max(1, (y1 - y0) / 4);
            const int stepX = std::max(1, (x1 - x0) / 4);
            uint32_t n = 0;
            for (int yy = y0; yy < y1; yy += stepY) {
                for (int xx = x0; xx < x1; xx += stepX) {
                    const uint8_t* p = src.at(xx, yy);
                    acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2]; acc[3] += p[3];
                    ++n;
                }
            }
            uint8_t* d = dst.at(x, y);
            for (int c = 0; c < 4; ++c) d[c] = static_cast<uint8_t>(acc[c] / n);
        }
    }
    return dst;
}

void blendImages(const ImageRGBA8& a, const ImageRGBA8& b, float t, ImageRGBA8& out) {
    if (out.width != a.width || out.height != a.height) out.resize(a.width, a.height);
    const float wa = 1.0f - t, wb = t;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        out.pixels[i] = static_cast<uint8_t>(std::lround(wa * a.pixels[i] + wb * b.pixels[i]));
    }
}

}  // namespace gfg
