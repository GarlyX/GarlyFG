#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace gfg {

// Lanczos-3 weight.
inline float lanczos3(float x) {
    x = std::fabs(x);
    if (x < 1e-6f) return 1.0f;
    if (x >= 3.0f) return 0.0f;
    const float px = 3.14159265f * x;
    return 3.0f * std::sin(px) * std::sin(px / 3.0f) / (px * px);
}

// float32 -> float16 -> float32 with round-to-nearest-even (what a R16_FLOAT UAV store does).
inline float toHalfPrecision(float f) {
    uint32_t x;
    std::memcpy(&x, &f, 4);
    const uint32_t sign = x & 0x80000000u;
    const int32_t exp = static_cast<int32_t>((x >> 23) & 0xFF) - 127 + 15;
    uint32_t mant = x & 0x7FFFFFu;
    uint32_t h;
    if (exp >= 31) {
        h = 0x7C00u;  // overflow -> inf (not reached for luma)
    } else if (exp <= 0) {
        if (exp < -10) {
            h = 0;
        } else {
            mant |= 0x800000u;
            const uint32_t shift = static_cast<uint32_t>(14 - exp);
            h = mant >> shift;
            const uint32_t rem = mant & ((1u << shift) - 1u), mid = 1u << (shift - 1u);
            if (rem > mid || (rem == mid && (h & 1u))) ++h;
        }
    } else {
        h = (static_cast<uint32_t>(exp) << 10) | (mant >> 13);
        const uint32_t rem = mant & 0x1FFFu;
        if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) ++h;
    }
    // back to float32
    const uint32_t he = (h >> 10) & 0x1Fu, hm = h & 0x3FFu;
    float out;
    if (he == 0) {
        out = static_cast<float>(hm) * (1.0f / 16777216.0f);  // subnormal: hm * 2^-24
    } else {
        const uint32_t bits = ((he - 15u + 127u) << 23) | (hm << 13);
        std::memcpy(&out, &bits, 4);
    }
    return sign ? -out : out;
}

}  // namespace gfg
