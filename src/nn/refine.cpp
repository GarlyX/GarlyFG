#include "nn/refine.hpp"

#include <algorithm>
#include <cmath>

namespace gfg::nn {

namespace {
#include "nn/refine_weights.inc"
}  // namespace

const std::vector<float>& refineWeights() {
    static const std::vector<float> w = [] {
        std::vector<float> v;
        v.reserve(kWeightCount);
        v.insert(v.end(), std::begin(kNnW1), std::end(kNnW1));
        v.insert(v.end(), std::begin(kNnB1), std::end(kNnB1));
        v.insert(v.end(), std::begin(kNnW2), std::end(kNnW2));
        v.insert(v.end(), std::begin(kNnB2), std::end(kNnB2));
        v.insert(v.end(), std::begin(kNnW3), std::end(kNnW3));
        v.insert(v.end(), std::begin(kNnB3), std::end(kNnB3));
        return v;
    }();
    return w;
}

void refine(const ImageRGBA8& interp, const ImageRGBA8& prev, const ImageRGBA8& next, ImageRGBA8& dst,
            ThreadPool* pool) {
    const int w = interp.width, h = interp.height;
    if (dst.width != w || dst.height != h) dst.resize(w, h);
    const std::vector<float>& W = refineWeights();
    // Hidden layer 1 for every pixel (needed by the 3x3 second layer).
    std::vector<float> h1(static_cast<size_t>(w) * h * kHidden);
    auto pass1 = [&](int y0, int y1) {
        float in[kIn][3][3];
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < w; ++x) {
                for (int ky = 0; ky < 3; ++ky)
                    for (int kx = 0; kx < 3; ++kx) {
                        const int sx = std::clamp(x + kx - 1, 0, w - 1), sy = std::clamp(y + ky - 1, 0, h - 1);
                        const uint8_t* a = interp.at(sx, sy);
                        const uint8_t* b = prev.at(sx, sy);
                        const uint8_t* c = next.at(sx, sy);
                        for (int k = 0; k < 3; ++k) {
                            in[k][ky][kx] = a[k] / 255.0f;
                            in[3 + k][ky][kx] = b[k] / 255.0f;
                            in[6 + k][ky][kx] = c[k] / 255.0f;
                        }
                    }
                float* o = &h1[(static_cast<size_t>(y) * w + x) * kHidden];
                for (int oc = 0; oc < kHidden; ++oc) {
                    float s = W[kOffB1 + oc];
                    const float* wp = &W[kOffW1 + oc * kIn * 9];
                    for (int ic = 0; ic < kIn; ++ic)
                        for (int ky = 0; ky < 3; ++ky)
                            for (int kx = 0; kx < 3; ++kx) s += wp[(ic * 3 + ky) * 3 + kx] * in[ic][ky][kx];
                    o[oc] = std::max(0.0f, s);
                }
            }
    };
    auto pass2 = [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < w; ++x) {
                float h2[kHidden];
                for (int oc = 0; oc < kHidden; ++oc) {
                    float s = W[kOffB2 + oc];
                    const float* wp = &W[kOffW2 + oc * kHidden * 9];
                    for (int ky = 0; ky < 3; ++ky)
                        for (int kx = 0; kx < 3; ++kx) {
                            const int sx = std::clamp(x + kx - 1, 0, w - 1), sy = std::clamp(y + ky - 1, 0, h - 1);
                            const float* hp = &h1[(static_cast<size_t>(sy) * w + sx) * kHidden];
                            for (int ic = 0; ic < kHidden; ++ic) s += wp[(ic * 3 + ky) * 3 + kx] * hp[ic];
                        }
                    h2[oc] = std::max(0.0f, s);
                }
                const uint8_t* src = interp.at(x, y);
                uint8_t* d = dst.at(x, y);
                for (int k = 0; k < kOut; ++k) {
                    float r = W[kOffB3 + k];
                    for (int ic = 0; ic < kHidden; ++ic) r += W[kOffW3 + k * kHidden + ic] * h2[ic];
                    const float v = src[k] / 255.0f + r;
                    d[k] = static_cast<uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
                }
                d[3] = src[3];
            }
    };
    if (pool) {
        pool->parallelFor(h, pass1, 4);
        pool->parallelFor(h, pass2, 4);
    } else {
        pass1(0, h);
        pass2(0, h);
    }
}

}  // namespace gfg::nn
