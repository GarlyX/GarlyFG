#pragma once
// Cell buffer with truecolor attributes and diff based VT rendering.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "garlyfg/image.hpp"

namespace gfg::tui {

struct Color {
    uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b; }
    bool operator!=(const Color& o) const { return !(*this == o); }
};

struct Cell {
    char32_t ch = U' ';
    Color fg{200, 200, 200};
    Color bg{0, 0, 0};
    bool bold = false;
    bool operator==(const Cell& o) const { return ch == o.ch && fg == o.fg && bg == o.bg && bold == o.bold; }
};

namespace theme {
inline constexpr Color kBg{14, 16, 22};
inline constexpr Color kPanel{20, 23, 31};
inline constexpr Color kBorder{58, 66, 88};
inline constexpr Color kBorderHi{0, 190, 170};
inline constexpr Color kText{205, 210, 222};
inline constexpr Color kDim{120, 128, 148};
inline constexpr Color kAccent{0, 214, 190};
inline constexpr Color kAccent2{255, 170, 40};
inline constexpr Color kGood{90, 220, 120};
inline constexpr Color kBad{245, 85, 95};
inline constexpr Color kSelBg{36, 48, 70};
inline constexpr Color kTitleBg{0, 120, 110};
}  // namespace theme

class Canvas {
public:
    void resize(int w, int h);
    int width() const { return w_; }
    int height() const { return h_; }

    void clear(Color bg);
    Cell* at(int x, int y);
    const Cell* at(int x, int y) const;

    void put(int x, int y, char32_t ch, Color fg);
    void put(int x, int y, char32_t ch, Color fg, Color bg);
    void fill(int x, int y, int w, int h, Color bg);
    // Writes UTF-8 text keeping the cell background. Returns columns written.
    int text(int x, int y, std::string_view utf8, Color fg, bool bold = false, int maxCols = -1);
    int textBg(int x, int y, std::string_view utf8, Color fg, Color bg, bool bold = false, int maxCols = -1);
    void box(int x, int y, int w, int h, Color border, Color bg, std::string_view title = {}, Color titleFg = theme::kAccent);
    void gauge(int x, int y, int w, float frac, Color on, Color off);
    void sparkline(int x, int y, int w, const std::vector<float>& values, float maxValue, Color fg);
    // Half-block image: img.width columns, img.height / 2 rows.
    void image(int x, int y, const ImageRGBA8& img);

    // VT sequence that turns `prev` (may be null / different size) into this canvas.
    std::string render(const Canvas* prev) const;
    // Plain text dump (no colors), used by --ui-test.
    std::string plainText() const;

private:
    int w_ = 0, h_ = 0;
    std::vector<Cell> cells_;
};

std::u32string decodeUtf8(std::string_view s);
void appendUtf8(std::string& out, char32_t c);
int textWidth(std::string_view utf8);

}  // namespace gfg::tui
