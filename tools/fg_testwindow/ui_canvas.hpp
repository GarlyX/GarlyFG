#pragma once
// UI layer of the test game (info panel, game HUD, subtitles): a premultiplied RGBA8 image the size of the render
// target, composited over the scene on the GPU. Text and shapes are rasterised by GDI as white coverage on black
// (anti-aliased, real fonts), then blended in with a colour and opacity, optionally with a dark outline like game
// subtitles. Only the changed rectangles are uploaded (dirty list).

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

class UiCanvas {
public:
    UiCanvas() = default;
    ~UiCanvas();
    UiCanvas(const UiCanvas&) = delete;
    UiCanvas& operator=(const UiCanvas&) = delete;

    void resize(int width, int height);  // clears everything
    int width() const { return width_; }
    int height() const { return height_; }
    const uint8_t* pixels() const { return pixels_.data(); }

    void clear(int x, int y, int w, int h);  // transparent
    void fillRect(int x, int y, int w, int h, uint32_t rgb, float alpha);
    enum Align { Left, Center, Right };
    // Returns the text width in pixels. `outline`: dark edge of `outline` pixels (subtitles, HUD over the world).
    int text(int x, int y, const std::wstring& s, int px, uint32_t rgb, float alpha = 1.0f, int outline = 0,
             bool bold = false, Align align = Left);
    int textWidth(const std::wstring& s, int px, bool bold = false);
    // GDI shapes: draw in white with dc() inside the rectangle, then endShape() blends the coverage in.
    HDC beginShape(int x, int y, int w, int h);
    void endShape(uint32_t rgb, float alpha);

    struct Box {
        int x, y, w, h;
    };
    std::vector<Box> takeDirty();

private:
    HFONT font(int px, bool bold);
    void clip(int& x, int& y, int& w, int& h) const;
    void blendCoverage(int x, int y, int w, int h, uint32_t rgb, float alpha, int outline);
    void markDirty(int x, int y, int w, int h);

    int width_ = 0, height_ = 0;
    std::vector<uint8_t> pixels_;  // premultiplied RGBA
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ oldBitmap_ = nullptr;
    uint8_t* scratch_ = nullptr;  // GDI DIB (BGRA, top-down): coverage in the red channel
    struct Font {
        int px;
        bool bold;
        HFONT h;
    };
    std::vector<Font> fonts_;
    std::vector<Box> dirty_;
    int shapeX_ = 0, shapeY_ = 0, shapeW_ = 0, shapeH_ = 0;
    std::vector<float> outlineCov_;
};
