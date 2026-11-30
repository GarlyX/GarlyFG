#pragma once
// Direct2D / DirectWrite drawing layer of the GUI. Coordinates are DIPs (1/96 inch); the render target maps them to
// pixels with the window DPI. Two targets: a window (HwndRenderTarget) and an offscreen WIC bitmap (--ui-test
// screenshots). Only Windows system components are used (d2d1, dwrite, windowscodecs).

#include <windows.h>

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "garlyfg/image.hpp"

namespace gfg::gui {

using Microsoft::WRL::ComPtr;
using Rgb = uint32_t;  // 0xRRGGBB

struct RectF {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    RectF inset(float d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
    RectF inset(float dx, float dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
    RectF intersect(const RectF& o) const;
};

enum class Face { Body, Heading, Mono, Icon };
enum class Align { Left, Center, Right };

struct TextStyle {
    float size = 13.0f;
    int weight = 400;  // DWRITE_FONT_WEIGHT
    Face face = Face::Body;
    Rgb color = 0xEDEDED;
    float alpha = 1.0f;
    Align align = Align::Left;
    bool vcenter = true;  // vertically centred in the rectangle (else top aligned)
    bool wrap = false;    // word wrap; otherwise one line cut with an ellipsis
};

std::wstring widen(std::string_view utf8);

class Gfx {
public:
    Gfx();
    ~Gfx();
    Gfx(const Gfx&) = delete;
    Gfx& operator=(const Gfx&) = delete;

    bool ok() const { return d2d_ && dwrite_; }
    // Window target; `dpi` is the window DPI (96 = 100 %).
    bool attach(HWND hwnd, float dpi);
    void resize(int widthPx, int heightPx);
    void setDpi(float dpi);
    // Offscreen target of widthDip x heightDip at `scale` (pixels per DIP).
    bool createOffscreen(int widthDip, int heightDip, float scale);
    bool savePng(const std::wstring& path);
    float scale() const { return dpi_ / 96.0f; }
    ID2D1RenderTarget* target() const { return target_.Get(); }  // for drawing with other D2D code
    bool occluded();

    bool begin();
    void end();  // recreates the device resources after a device loss

    void clear(Rgb c);
    void fill(const RectF& r, Rgb c, float a = 1.0f);
    void fillRound(const RectF& r, float radius, Rgb c, float a = 1.0f);
    void strokeRound(const RectF& r, float radius, Rgb c, float width = 1.0f, float a = 1.0f);
    void line(float x0, float y0, float x1, float y1, Rgb c, float width = 1.0f, float a = 1.0f);
    void circle(float cx, float cy, float r, Rgb c, float a = 1.0f);
    void gradientV(const RectF& r, Rgb top, float aTop, Rgb bottom, float aBottom);
    void text(std::string_view utf8, const RectF& r, const TextStyle& s);
    void textW(const std::wstring& s, const RectF& r, const TextStyle& st);
    float measure(std::string_view utf8, const TextStyle& s);
    float measureHeight(std::string_view utf8, float width, const TextStyle& s);  // wrapped paragraph height
    void icon(wchar_t glyph, const RectF& r, float size, Rgb c, float a = 1.0f);
    // RGBA8 image scaled into dst (linear filtering). Reuses one GPU bitmap while the size stays the same.
    void image(const ImageRGBA8& img, const RectF& dst);
    // Line chart of values (oldest first) over `area`, y from 0 to maxValue; optional area fill under the line.
    void chart(const std::vector<float>& values, int capacity, const RectF& area, float maxValue, Rgb c, float width,
               bool fillArea);
    void pushClip(const RectF& r);
    void popClip();

private:
    IDWriteTextFormat* format(Face face, float size, int weight);
    void createTargetResources();
    void releaseTargetResources();
    const wchar_t* family(Face f) const;
    ID2D1SolidColorBrush* brush(Rgb c, float a);

    ComPtr<ID2D1Factory> d2d_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IWICImagingFactory> wic_;
    ComPtr<ID2D1HwndRenderTarget> hwndTarget_;
    ComPtr<IWICBitmap> wicBitmap_;
    ComPtr<ID2D1RenderTarget> target_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1Bitmap> imageBitmap_;
    int imageW_ = 0, imageH_ = 0;
    std::vector<uint8_t> swizzle_;
    HWND hwnd_ = nullptr;
    float dpi_ = 96.0f;
    struct Format {
        Face face;
        int size10;
        int weight;
        ComPtr<IDWriteTextFormat> fmt;
    };
    std::vector<Format> formats_;
    std::wstring bodyFamily_, iconFamily_;
    bool comInit_ = false;
};

}  // namespace gfg::gui
