#include "ui_canvas.hpp"

#include <algorithm>
#include <cstring>

UiCanvas::~UiCanvas() {
    for (Font& f : fonts_) DeleteObject(f.h);
    if (dc_) {
        SelectObject(dc_, oldBitmap_);
        DeleteDC(dc_);
    }
    if (bitmap_) DeleteObject(bitmap_);
}

void UiCanvas::resize(int width, int height) {
    if (dc_) {
        SelectObject(dc_, oldBitmap_);
        DeleteDC(dc_);
        dc_ = nullptr;
    }
    if (bitmap_) {
        DeleteObject(bitmap_);
        bitmap_ = nullptr;
    }
    width_ = std::max(1, width);
    height_ = std::max(1, height);
    pixels_.assign(static_cast<size_t>(width_) * height_ * 4, 0);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width_;
    bmi.bmiHeader.biHeight = -height_;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    dc_ = CreateCompatibleDC(nullptr);
    bitmap_ = CreateDIBSection(dc_, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    scratch_ = static_cast<uint8_t*>(bits);
    oldBitmap_ = SelectObject(dc_, bitmap_);
    SetBkMode(dc_, TRANSPARENT);
    SetTextColor(dc_, RGB(255, 255, 255));
    dirty_.clear();
    markDirty(0, 0, width_, height_);
}

void UiCanvas::clip(int& x, int& y, int& w, int& h) const {
    const int x1 = std::min(width_, x + w), y1 = std::min(height_, y + h);
    x = std::max(0, x);
    y = std::max(0, y);
    w = std::max(0, x1 - x);
    h = std::max(0, y1 - y);
}

void UiCanvas::markDirty(int x, int y, int w, int h) {
    clip(x, y, w, h);
    if (w <= 0 || h <= 0) return;
    for (Box& b : dirty_) {  // grow an overlapping box instead of adding one
        if (x < b.x + b.w && b.x < x + w && y < b.y + b.h && b.y < y + h) {
            const int x0 = std::min(x, b.x), y0 = std::min(y, b.y);
            const int x1 = std::max(x + w, b.x + b.w), y1 = std::max(y + h, b.y + b.h);
            b = {x0, y0, x1 - x0, y1 - y0};
            return;
        }
    }
    dirty_.push_back({x, y, w, h});
}

std::vector<UiCanvas::Box> UiCanvas::takeDirty() {
    std::vector<Box> d;
    d.swap(dirty_);
    return d;
}

void UiCanvas::clear(int x, int y, int w, int h) {
    clip(x, y, w, h);
    if (w <= 0 || h <= 0) return;
    for (int r = y; r < y + h; ++r)
        std::memset(&pixels_[(static_cast<size_t>(r) * width_ + x) * 4], 0, static_cast<size_t>(w) * 4);
    markDirty(x, y, w, h);
}

void UiCanvas::fillRect(int x, int y, int w, int h, uint32_t rgb, float alpha) {
    clip(x, y, w, h);
    if (w <= 0 || h <= 0) return;
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    const float sr = ((rgb >> 16) & 255) * a, sg = ((rgb >> 8) & 255) * a, sb = (rgb & 255) * a, sa = 255.0f * a;
    const float k = 1.0f - a;
    for (int r = y; r < y + h; ++r) {
        uint8_t* p = &pixels_[(static_cast<size_t>(r) * width_ + x) * 4];
        for (int c = 0; c < w; ++c, p += 4) {
            p[0] = static_cast<uint8_t>(sr + p[0] * k + 0.5f);
            p[1] = static_cast<uint8_t>(sg + p[1] * k + 0.5f);
            p[2] = static_cast<uint8_t>(sb + p[2] * k + 0.5f);
            p[3] = static_cast<uint8_t>(sa + p[3] * k + 0.5f);
        }
    }
    markDirty(x, y, w, h);
}

HFONT UiCanvas::font(int px, bool bold) {
    for (const Font& f : fonts_)
        if (f.px == px && f.bold == bold) return f.h;
    HFONT h = CreateFontW(-px, 0, 0, 0, bold ? FW_BOLD : FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    fonts_.push_back({px, bold, h});
    return h;
}

int UiCanvas::textWidth(const std::wstring& s, int px, bool bold) {
    if (!dc_ || s.empty()) return 0;
    SelectObject(dc_, font(px, bold));
    SIZE sz{};
    GetTextExtentPoint32W(dc_, s.c_str(), static_cast<int>(s.size()), &sz);
    return sz.cx;
}

void UiCanvas::blendCoverage(int x, int y, int w, int h, uint32_t rgb, float alpha, int outline) {
    GdiFlush();
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    const float cr = static_cast<float>((rgb >> 16) & 255), cg = static_cast<float>((rgb >> 8) & 255),
                cb = static_cast<float>(rgb & 255);
    auto cov = [&](int cx, int cy) { return scratch_[(static_cast<size_t>(cy) * width_ + cx) * 4 + 2] * (1.0f / 255.0f); };
    if (outline > 0) {  // dark edge: the coverage widened by `outline` pixels, drawn first
        outlineCov_.assign(static_cast<size_t>(w) * h, 0.0f);
        for (int r = 0; r < h; ++r)
            for (int c = 0; c < w; ++c) {
                float m = 0.0f;
                for (int dy = -outline; dy <= outline && m < 1.0f; ++dy) {
                    const int yy = y + r + dy;
                    if (yy < y || yy >= y + h) continue;
                    for (int dx = -outline; dx <= outline; ++dx) {
                        const int xx = x + c + dx;
                        if (xx < x || xx >= x + w || dx * dx + dy * dy > outline * outline + 1) continue;
                        m = std::max(m, cov(xx, yy));
                    }
                }
                outlineCov_[static_cast<size_t>(r) * w + c] = m;
            }
    }
    for (int r = 0; r < h; ++r) {
        uint8_t* p = &pixels_[(static_cast<size_t>(y + r) * width_ + x) * 4];
        for (int c = 0; c < w; ++c, p += 4) {
            if (outline > 0) {
                const float oa = outlineCov_[static_cast<size_t>(r) * w + c] * a * 0.85f;
                if (oa > 0.0f) {
                    const float k = 1.0f - oa;
                    p[0] = static_cast<uint8_t>(p[0] * k + 0.5f);
                    p[1] = static_cast<uint8_t>(p[1] * k + 0.5f);
                    p[2] = static_cast<uint8_t>(p[2] * k + 0.5f);
                    p[3] = static_cast<uint8_t>(255.0f * oa + p[3] * k + 0.5f);
                }
            }
            const float ta = cov(x + c, y + r) * a;
            if (ta <= 0.0f) continue;
            const float k = 1.0f - ta;
            p[0] = static_cast<uint8_t>(cr * ta + p[0] * k + 0.5f);
            p[1] = static_cast<uint8_t>(cg * ta + p[1] * k + 0.5f);
            p[2] = static_cast<uint8_t>(cb * ta + p[2] * k + 0.5f);
            p[3] = static_cast<uint8_t>(255.0f * ta + p[3] * k + 0.5f);
        }
    }
    markDirty(x, y, w, h);
}

int UiCanvas::text(int x, int y, const std::wstring& s, int px, uint32_t rgb, float alpha, int outline, bool bold,
                   Align align) {
    if (!dc_ || s.empty()) return 0;
    SelectObject(dc_, font(px, bold));
    SIZE sz{};
    GetTextExtentPoint32W(dc_, s.c_str(), static_cast<int>(s.size()), &sz);
    if (align == Center) x -= sz.cx / 2;
    else if (align == Right) x -= sz.cx;
    int rx = x - outline - 1, ry = y - outline - 1, rw = sz.cx + 2 * outline + 2, rh = sz.cy + 2 * outline + 2;
    clip(rx, ry, rw, rh);
    if (rw <= 0 || rh <= 0) return sz.cx;
    GdiFlush();
    for (int r = ry; r < ry + rh; ++r) std::memset(scratch_ + (static_cast<size_t>(r) * width_ + rx) * 4, 0, static_cast<size_t>(rw) * 4);
    TextOutW(dc_, x, y, s.c_str(), static_cast<int>(s.size()));
    blendCoverage(rx, ry, rw, rh, rgb, alpha, outline);
    return sz.cx;
}

HDC UiCanvas::beginShape(int x, int y, int w, int h) {
    clip(x, y, w, h);
    shapeX_ = x;
    shapeY_ = y;
    shapeW_ = w;
    shapeH_ = h;
    GdiFlush();
    for (int r = y; r < y + h; ++r) std::memset(scratch_ + (static_cast<size_t>(r) * width_ + x) * 4, 0, static_cast<size_t>(w) * 4);
    SelectObject(dc_, GetStockObject(WHITE_BRUSH));
    SelectObject(dc_, GetStockObject(WHITE_PEN));
    IntersectClipRect(dc_, x, y, x + w, y + h);
    return dc_;
}

void UiCanvas::endShape(uint32_t rgb, float alpha) {
    SelectClipRgn(dc_, nullptr);
    if (shapeW_ > 0 && shapeH_ > 0) blendCoverage(shapeX_, shapeY_, shapeW_, shapeH_, rgb, alpha, 0);
}
