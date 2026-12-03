#include "garlyfg/metrics.hpp"

#include <algorithm>
#include <functional>
#include <vector>
#include <cmath>

namespace gfg {

double psnr(const ImageRGBA8& a, const ImageRGBA8& b) {
    if (a.width != b.width || a.height != b.height || a.empty()) return 0.0;
    double se = 0.0;
    const size_t n = static_cast<size_t>(a.width) * a.height;
    for (size_t i = 0; i < n; ++i) {
        for (int c = 0; c < 3; ++c) {
            const double d = static_cast<double>(a.pixels[i * 4 + c]) - b.pixels[i * 4 + c];
            se += d * d;
        }
    }
    const double mse = se / (static_cast<double>(n) * 3.0);
    if (mse <= 1e-10) return 99.0;
    return std::min(99.0, 10.0 * std::log10(255.0 * 255.0 / mse));
}

double meanAbsDiff(const ImageRGBA8& a, const ImageRGBA8& b) {
    if (a.width != b.width || a.height != b.height || a.empty()) return 255.0;
    double s = 0.0;
    const size_t n = static_cast<size_t>(a.width) * a.height;
    for (size_t i = 0; i < n; ++i)
        for (int c = 0; c < 3; ++c) s += std::abs(static_cast<int>(a.pixels[i * 4 + c]) - b.pixels[i * 4 + c]);
    return s / (static_cast<double>(n) * 3.0);
}

double ssim(const ImageRGBA8& a, const ImageRGBA8& b) {
    if (a.width != b.width || a.height != b.height || a.width < 8 || a.height < 8) return 0.0;
    auto luma = [](const uint8_t* p) { return 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]; };
    constexpr double C1 = (0.01 * 255) * (0.01 * 255);
    constexpr double C2 = (0.03 * 255) * (0.03 * 255);
    double total = 0.0;
    int windows = 0;
    for (int y = 0; y + 8 <= a.height; y += 4) {
        for (int x = 0; x + 8 <= a.width; x += 4) {
            double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
            for (int j = 0; j < 8; ++j) {
                for (int i = 0; i < 8; ++i) {
                    const double la = luma(a.at(x + i, y + j));
                    const double lb = luma(b.at(x + i, y + j));
                    sa += la; sb += lb; saa += la * la; sbb += lb * lb; sab += la * lb;
                }
            }
            const double n = 64.0;
            const double ma = sa / n, mb = sb / n;
            const double va = saa / n - ma * ma, vb = sbb / n - mb * mb, cov = sab / n - ma * mb;
            total += ((2 * ma * mb + C1) * (2 * cov + C2)) / ((ma * ma + mb * mb + C1) * (va + vb + C2));
            ++windows;
        }
    }
    return windows ? total / windows : 0.0;
}

double borderPsnr(const ImageRGBA8& a, const ImageRGBA8& b, int strip) {
    if (a.width != b.width || a.height != b.height || a.empty()) return 0.0;
    strip = std::max(1, std::min(strip, std::min(a.width, a.height) / 4));
    double se = 0.0;
    size_t n = 0;
    for (int y = 0; y < a.height; ++y) {
        const bool rowIn = y < strip || y >= a.height - strip;
        for (int x = 0; x < a.width; ++x) {
            if (!rowIn && x >= strip && x < a.width - strip) {
                x = a.width - strip - 1;  // skip the interior of this row
                continue;
            }
            const size_t i = (static_cast<size_t>(y) * a.width + x) * 4;
            for (int c = 0; c < 3; ++c) {
                const double d = static_cast<double>(a.pixels[i + c]) - b.pixels[i + c];
                se += d * d;
            }
            ++n;
        }
    }
    const double mse = se / (static_cast<double>(n) * 3.0);
    if (mse <= 1e-10) return 99.0;
    return std::min(99.0, 10.0 * std::log10(255.0 * 255.0 / mse));
}

double worstBlockShare(const ImageRGBA8& a, const ImageRGBA8& b, int block, double fraction) {
    if (a.width != b.width || a.height != b.height || a.empty() || block < 1) return 0.0;
    const int bw = a.width / block, bh = a.height / block;
    if (bw < 1 || bh < 1) return 0.0;
    std::vector<double> e(static_cast<size_t>(bw) * bh, 0.0);
    double total = 0.0;
    for (int y = 0; y < bh * block; ++y)
        for (int x = 0; x < bw * block; ++x) {
            const size_t i = (static_cast<size_t>(y) * a.width + x) * 4;
            double se = 0.0;
            for (int c = 0; c < 3; ++c) {
                const double d = static_cast<double>(a.pixels[i + c]) - b.pixels[i + c];
                se += d * d;
            }
            e[static_cast<size_t>(y / block) * bw + x / block] += se;
            total += se;
        }
    if (total <= 0.0) return 0.0;
    const size_t n = std::max<size_t>(1, static_cast<size_t>(e.size() * fraction));
    std::nth_element(e.begin(), e.begin() + static_cast<std::ptrdiff_t>(n - 1), e.end(), std::greater<double>());
    double worst = 0.0;
    for (size_t k = 0; k < n; ++k) worst += e[k];
    return worst / total;
}

double edgePsnr(const ImageRGBA8& out, const ImageRGBA8& ref) {
    if (out.width != ref.width || out.height != ref.height || ref.width < 3 || ref.height < 3) return 0.0;
    auto luma = [&](int x, int y) {
        const uint8_t* p = ref.at(x, y);
        return 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
    };
    double wse = 0.0, wsum = 0.0;
    for (int y = 1; y < ref.height - 1; ++y) {
        for (int x = 1; x < ref.width - 1; ++x) {
            const double gx = luma(x + 1, y) - luma(x - 1, y);
            const double gy = luma(x, y + 1) - luma(x, y - 1);
            const double w = std::sqrt(gx * gx + gy * gy);
            if (w < 4.0) continue;  // flat area: not an edge
            const uint8_t* a = out.at(x, y);
            const uint8_t* b = ref.at(x, y);
            double se = 0.0;
            for (int c = 0; c < 3; ++c) {
                const double d = static_cast<double>(a[c]) - b[c];
                se += d * d;
            }
            wse += w * se / 3.0;
            wsum += w;
        }
    }
    if (wsum <= 0.0) return 99.0;
    const double mse = wse / wsum;
    if (mse <= 1e-10) return 99.0;
    return std::min(99.0, 10.0 * std::log10(255.0 * 255.0 / mse));
}

double errorFlicker(const ImageRGBA8& out0, const ImageRGBA8& ref0, const ImageRGBA8& out1, const ImageRGBA8& ref1) {
    if (out0.pixels.size() != ref0.pixels.size() || out1.pixels.size() != ref1.pixels.size() ||
        out0.pixels.size() != out1.pixels.size() || out0.empty())
        return 0.0;
    double s = 0.0;
    const size_t n = static_cast<size_t>(out0.width) * out0.height;
    for (size_t i = 0; i < n; ++i) {
        for (int c = 0; c < 3; ++c) {
            const size_t k = i * 4 + c;
            const int e0 = static_cast<int>(out0.pixels[k]) - ref0.pixels[k];
            const int e1 = static_cast<int>(out1.pixels[k]) - ref1.pixels[k];
            s += std::abs(e1 - e0);
        }
    }
    return s / (static_cast<double>(n) * 3.0);
}

}  // namespace gfg
