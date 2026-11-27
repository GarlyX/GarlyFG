#include "tui/canvas.hpp"

#include <algorithm>
#include <cmath>

namespace gfg::tui {

std::u32string decodeUtf8(std::string_view s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        char32_t cp = 0;
        int extra = 0;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c >> 5) == 0x6) { cp = c & 0x1F; extra = 1; }
        else if ((c >> 4) == 0xE) { cp = c & 0x0F; extra = 2; }
        else if ((c >> 3) == 0x1E) { cp = c & 0x07; extra = 3; }
        else { ++i; out.push_back(U'?'); continue; }
        if (i + static_cast<size_t>(extra) >= s.size()) {  // truncated sequence
            out.push_back(U'?');
            break;
        }
        for (int k = 1; k <= extra; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        out.push_back(cp);
        i += static_cast<size_t>(extra) + 1;
    }
    return out;
}

void appendUtf8(std::string& out, char32_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (c >> 6)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (c >> 12)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (c >> 18)));
        out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

int textWidth(std::string_view utf8) { return static_cast<int>(decodeUtf8(utf8).size()); }

void Canvas::resize(int w, int h) {
    w_ = std::max(0, w);
    h_ = std::max(0, h);
    cells_.assign(static_cast<size_t>(w_) * h_, Cell{});
}

void Canvas::clear(Color bg) {
    for (auto& c : cells_) c = Cell{U' ', theme::kText, bg, false};
}

Cell* Canvas::at(int x, int y) {
    if (x < 0 || y < 0 || x >= w_ || y >= h_) return nullptr;
    return &cells_[static_cast<size_t>(y) * w_ + x];
}

const Cell* Canvas::at(int x, int y) const {
    if (x < 0 || y < 0 || x >= w_ || y >= h_) return nullptr;
    return &cells_[static_cast<size_t>(y) * w_ + x];
}

void Canvas::put(int x, int y, char32_t ch, Color fg) {
    if (Cell* c = at(x, y)) {
        c->ch = ch;
        c->fg = fg;
        c->bold = false;
    }
}

void Canvas::put(int x, int y, char32_t ch, Color fg, Color bg) {
    if (Cell* c = at(x, y)) {
        c->ch = ch;
        c->fg = fg;
        c->bg = bg;
        c->bold = false;
    }
}

void Canvas::fill(int x, int y, int w, int h, Color bg) {
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i)
            if (Cell* c = at(i, j)) { c->ch = U' '; c->bg = bg; c->bold = false; }
}

int Canvas::text(int x, int y, std::string_view utf8, Color fg, bool bold, int maxCols) {
    const auto s = decodeUtf8(utf8);
    int n = 0;
    for (char32_t ch : s) {
        if (maxCols >= 0 && n >= maxCols) break;
        if (Cell* c = at(x + n, y)) {
            c->ch = ch;
            c->fg = fg;
            c->bold = bold;
        }
        ++n;
    }
    return n;
}

int Canvas::textBg(int x, int y, std::string_view utf8, Color fg, Color bg, bool bold, int maxCols) {
    const auto s = decodeUtf8(utf8);
    int n = 0;
    for (char32_t ch : s) {
        if (maxCols >= 0 && n >= maxCols) break;
        if (Cell* c = at(x + n, y)) {
            c->ch = ch;
            c->fg = fg;
            c->bg = bg;
            c->bold = bold;
        }
        ++n;
    }
    return n;
}

void Canvas::box(int x, int y, int w, int h, Color border, Color bg, std::string_view title, Color titleFg) {
    if (w < 2 || h < 2) return;
    fill(x, y, w, h, bg);
    for (int i = x + 1; i < x + w - 1; ++i) {
        put(i, y, U'─', border);
        put(i, y + h - 1, U'─', border);
    }
    for (int j = y + 1; j < y + h - 1; ++j) {
        put(x, j, U'│', border);
        put(x + w - 1, j, U'│', border);
    }
    put(x, y, U'╭', border);
    put(x + w - 1, y, U'╮', border);
    put(x, y + h - 1, U'╰', border);
    put(x + w - 1, y + h - 1, U'╯', border);
    if (!title.empty()) {
        put(x + 1, y, U' ', border);
        const int n = text(x + 2, y, title, titleFg, true, w - 5);
        put(x + 2 + n, y, U' ', border);
    }
}

void Canvas::gauge(int x, int y, int w, float frac, Color on, Color off) {
    static const char32_t kParts[] = {U' ', U'▏', U'▎', U'▍', U'▌', U'▋', U'▊', U'▉', U'█'};
    frac = std::clamp(frac, 0.0f, 1.0f);
    const float cells = frac * w;
    for (int i = 0; i < w; ++i) {
        const float f = std::clamp(cells - i, 0.0f, 1.0f);
        const int idx = static_cast<int>(std::lround(f * 8));
        if (Cell* c = at(x + i, y)) {
            c->ch = idx == 0 ? U'·' : kParts[idx];
            c->fg = idx == 0 ? off : on;
            c->bold = false;
        }
    }
}

void Canvas::sparkline(int x, int y, int w, const std::vector<float>& values, float maxValue, Color fg) {
    static const char32_t kBars[] = {U'▁', U'▂', U'▃', U'▄', U'▅', U'▆', U'▇', U'█'};
    if (maxValue <= 0) maxValue = 1;
    const int n = static_cast<int>(values.size());
    for (int i = 0; i < w; ++i) {
        const int vi = n - w + i;
        if (vi < 0) { put(x + i, y, U' ', fg); continue; }
        const float f = std::clamp(values[vi] / maxValue, 0.0f, 1.0f);
        put(x + i, y, kBars[std::min(7, static_cast<int>(f * 7.999f))], fg);
    }
}

void Canvas::image(int x, int y, const ImageRGBA8& img) {
    for (int j = 0; j < img.height; j += 2) {
        for (int i = 0; i < img.width; ++i) {
            const uint8_t* top = img.at(i, j);
            const uint8_t* bot = (j + 1 < img.height) ? img.at(i, j + 1) : top;
            if (Cell* c = at(x + i, y + j / 2)) {
                c->ch = U'▀';
                c->fg = {top[0], top[1], top[2]};
                c->bg = {bot[0], bot[1], bot[2]};
                c->bold = false;
            }
        }
    }
}

std::string Canvas::render(const Canvas* prev) const {
    const bool diff = prev && prev->w_ == w_ && prev->h_ == h_;
    std::string out;
    out.reserve(diff ? 4096 : static_cast<size_t>(w_) * h_ * 24);
    if (!diff) out += "\x1b[0m\x1b[2J";
    bool first = true;
    Color fg{}, bg{};
    bool bold = false;
    char buf[48];
    for (int y = 0; y < h_; ++y) {
        int lastX = -2;
        for (int x = 0; x < w_; ++x) {
            const Cell& c = cells_[static_cast<size_t>(y) * w_ + x];
            if (diff && prev->cells_[static_cast<size_t>(y) * w_ + x] == c) continue;
            if (x != lastX + 1) {
                std::snprintf(buf, sizeof(buf), "\x1b[%d;%dH", y + 1, x + 1);
                out += buf;
            }
            if (first || c.bold != bold) {
                out += c.bold ? "\x1b[1m" : "\x1b[22m";
                bold = c.bold;
            }
            if (first || c.fg != fg) {
                std::snprintf(buf, sizeof(buf), "\x1b[38;2;%d;%d;%dm", c.fg.r, c.fg.g, c.fg.b);
                out += buf;
                fg = c.fg;
            }
            if (first || c.bg != bg) {
                std::snprintf(buf, sizeof(buf), "\x1b[48;2;%d;%d;%dm", c.bg.r, c.bg.g, c.bg.b);
                out += buf;
                bg = c.bg;
            }
            first = false;
            appendUtf8(out, c.ch);
            lastX = x;
        }
    }
    return out;
}

std::string Canvas::plainText() const {
    std::string out;
    for (int y = 0; y < h_; ++y) {
        for (int x = 0; x < w_; ++x) appendUtf8(out, cells_[static_cast<size_t>(y) * w_ + x].ch);
        out.push_back('\n');
    }
    return out;
}

}  // namespace gfg::tui
