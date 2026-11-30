#pragma once
// Draws the FPS counter with Direct2D / DirectWrite (anti-aliased real fonts). Used by the overlay (into a texture on
// the game mode device) and by the GUI settings preview, so both look the same.

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <string>
#include <vector>

#include "garlyfg/counter_style.hpp"

namespace gfg::live {

class CounterRenderer {
public:
    CounterRenderer();

    // Counter block size in DIPs for these values; textPx is the main text height (style scale already applied).
    D2D1_SIZE_F measure(const CounterStyle& st, const CounterValues& v, const float* graph, int graphCount, float textPx);
    // Draws the block with its top-left corner at (x, y). graph: frame times as 0..1 bar heights (0.5 = on target).
    D2D1_SIZE_F draw(ID2D1RenderTarget* rt, const CounterStyle& st, const CounterValues& v, const float* graph,
                     int graphCount, float textPx, float x, float y);
    // Main text height for an overlay of the given height in pixels: 26 px at 1080p, scale 1.
    static float textPxFor(int overlayHeight, float scale);

private:
    struct Span {
        std::wstring text;
        bool accent;
        float sizeRel;  // relative to textPx
    };
    struct Row {
        std::vector<Span> spans;
        std::wstring label;  // list layout: label column
    };
    std::vector<Row> rows(const CounterStyle& st, const CounterValues& v) const;
    IDWriteTextFormat* format(const std::wstring& family, float size, bool bold);
    D2D1_SIZE_F layout(ID2D1RenderTarget* rt, const CounterStyle& st, const CounterValues& v, const float* graph,
                       int graphCount, float textPx, float x, float y);

    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    struct Format {
        std::wstring family;
        int size10;
        bool bold;
        Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt;
    };
    std::vector<Format> formats_;
};

}  // namespace gfg::live
