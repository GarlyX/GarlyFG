#include "garlyfg/image_io.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

#include "garlyfg/interpolator.hpp"

namespace gfg {

namespace {

struct FileCloser {
    void operator()(FILE* f) const { if (f) std::fclose(f); }
};
using FilePtr = std::unique_ptr<FILE, FileCloser>;

void setErr(std::string* e, const std::string& m) { if (e) *e = m; }

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
void wr32(uint8_t* p, uint32_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF; }
void wr16(uint8_t* p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; }

}  // namespace

bool loadBMP(const std::string& path, ImageRGBA8& out, std::string* error) {
    FilePtr f(std::fopen(path.c_str(), "rb"));
    if (!f) { setErr(error, "dosya açılamadı: " + path); return false; }
    uint8_t hdr[54];
    if (std::fread(hdr, 1, 54, f.get()) != 54 || hdr[0] != 'B' || hdr[1] != 'M') {
        setErr(error, "geçersiz BMP başlığı: " + path);
        return false;
    }
    const uint32_t dataOffset = rd32(hdr + 10);
    const int32_t w = static_cast<int32_t>(rd32(hdr + 18));
    int32_t h = static_cast<int32_t>(rd32(hdr + 22));
    const uint16_t bpp = rd16(hdr + 28);
    const uint32_t compression = rd32(hdr + 30);
    if ((bpp != 24 && bpp != 32) || (compression != 0 && compression != 3) || w <= 0 || h == 0) {
        setErr(error, "desteklenmeyen BMP (sadece 24/32 bit sıkıştırmasız): " + path);
        return false;
    }
    const bool topDown = h < 0;
    if (h < 0) h = -h;
    const int bytesPP = bpp / 8;
    const size_t stride = (static_cast<size_t>(w) * bytesPP + 3) & ~static_cast<size_t>(3);
    std::vector<uint8_t> rowBuf(stride);
    out.resize(w, h);
    std::fseek(f.get(), static_cast<long>(dataOffset), SEEK_SET);
    for (int y = 0; y < h; ++y) {
        if (std::fread(rowBuf.data(), 1, stride, f.get()) != stride) {
            setErr(error, "BMP verisi eksik: " + path);
            return false;
        }
        uint8_t* d = out.row(topDown ? y : h - 1 - y);
        for (int x = 0; x < w; ++x) {
            const uint8_t* s = rowBuf.data() + static_cast<size_t>(x) * bytesPP;
            d[x * 4 + 0] = s[2];
            d[x * 4 + 1] = s[1];
            d[x * 4 + 2] = s[0];
            d[x * 4 + 3] = bytesPP == 4 ? s[3] : 255;
        }
    }
    return true;
}

bool saveBMP(const std::string& path, const ImageRGBA8& img, std::string* error) {
    if (img.empty()) { setErr(error, "boş görüntü"); return false; }
    FilePtr f(std::fopen(path.c_str(), "wb"));
    if (!f) { setErr(error, "dosya yazılamadı: " + path); return false; }
    const size_t stride = (static_cast<size_t>(img.width) * 3 + 3) & ~static_cast<size_t>(3);
    const uint32_t dataSize = static_cast<uint32_t>(stride * img.height);
    uint8_t hdr[54] = {};
    hdr[0] = 'B'; hdr[1] = 'M';
    wr32(hdr + 2, 54 + dataSize);
    wr32(hdr + 10, 54);
    wr32(hdr + 14, 40);
    wr32(hdr + 18, static_cast<uint32_t>(img.width));
    wr32(hdr + 22, static_cast<uint32_t>(img.height));
    wr16(hdr + 26, 1);
    wr16(hdr + 28, 24);
    wr32(hdr + 34, dataSize);
    wr32(hdr + 38, 2835);
    wr32(hdr + 42, 2835);
    std::fwrite(hdr, 1, 54, f.get());
    std::vector<uint8_t> rowBuf(stride, 0);
    for (int y = img.height - 1; y >= 0; --y) {
        const uint8_t* s = img.row(y);
        for (int x = 0; x < img.width; ++x) {
            rowBuf[x * 3 + 0] = s[x * 4 + 2];
            rowBuf[x * 3 + 1] = s[x * 4 + 1];
            rowBuf[x * 3 + 2] = s[x * 4 + 0];
        }
        if (std::fwrite(rowBuf.data(), 1, stride, f.get()) != stride) {
            setErr(error, "yazma hatası: " + path);
            return false;
        }
    }
    return true;
}

ImageRGBA8 visualizeFlow(const FlowDebug& flow, int width, int height, float maxMagnitude) {
    ImageRGBA8 img(width, height);
    if (flow.gridWidth <= 0 || flow.gridHeight <= 0) return img;
    if (maxMagnitude <= 0.0f) {
        for (size_t i = 0; i + 1 < flow.xy.size(); i += 2)
            maxMagnitude = std::max(maxMagnitude, std::hypot(flow.xy[i], flow.xy[i + 1]));
        maxMagnitude = std::max(maxMagnitude, 1.0f);
    }
    constexpr float kPi = 3.14159265f;
    for (int y = 0; y < height; ++y) {
        const int gy = std::min(flow.gridHeight - 1, static_cast<int>(y / flow.cellSize));
        for (int x = 0; x < width; ++x) {
            const int gx = std::min(flow.gridWidth - 1, static_cast<int>(x / flow.cellSize));
            const size_t i = (static_cast<size_t>(gy) * flow.gridWidth + gx) * 2;
            const float fx = flow.xy[i], fy = flow.xy[i + 1];
            const float mag = std::min(1.0f, std::hypot(fx, fy) / maxMagnitude);
            const float hue = (std::atan2(fy, fx) + kPi) / (2.0f * kPi) * 6.0f;
            const int hi = static_cast<int>(hue) % 6;
            const float fr = hue - std::floor(hue);
            const float v = 1.0f, s = mag;
            const float p = v * (1 - s), q = v * (1 - s * fr), t = v * (1 - s * (1 - fr));
            float r = v, g = t, b = p;
            switch (hi) {
                case 0: r = v; g = t; b = p; break;
                case 1: r = q; g = v; b = p; break;
                case 2: r = p; g = v; b = t; break;
                case 3: r = p; g = q; b = v; break;
                case 4: r = t; g = p; b = v; break;
                default: r = v; g = p; b = q; break;
            }
            uint8_t* d = img.at(x, y);
            d[0] = static_cast<uint8_t>(r * 255); d[1] = static_cast<uint8_t>(g * 255);
            d[2] = static_cast<uint8_t>(b * 255); d[3] = 255;
        }
    }
    return img;
}

}  // namespace gfg
