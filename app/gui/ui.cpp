#include "gui/ui.hpp"

#include <algorithm>
#include <cmath>

namespace gfg::gui {

namespace {
constexpr float kRadius = 4.0f;
constexpr float kRowH = 30.0f;  // drop-down item height
}  // namespace

uint64_t Ui::hash(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h ? h : 1;
}

void Ui::beginFrame(const Input& in, float viewW, float viewH) {
    in_ = in;
    viewW_ = viewW;
    viewH_ = viewH;
    hand_ = false;
    redraw_ = false;
    clip_.clear();
    clip_.push_back({0, 0, viewW, viewH});
    popupCapture_ = false;
    if (openId_) {
        if (in_.escape) {
            openId_ = 0;
            redraw_ = true;
        } else if (popupRect_.contains(in_.mx, in_.my)) {
            popupCapture_ = true;  // widgets under the pop-up see no mouse
        } else if (in_.pressed && !popupAnchor_.contains(in_.mx, in_.my)) {
            openId_ = 0;  // click outside closes it and is swallowed
            in_.pressed = false;
            redraw_ = true;
        }
    }
    if (in_.pressed) active_ = 0;
}

bool Ui::interactive(const RectF& r) const {
    return !popupCapture_ && !clip_.empty() && clip_.back().contains(in_.mx, in_.my) && r.contains(in_.mx, in_.my);
}

bool Ui::hover(const RectF& r) const { return interactive(r); }

bool Ui::clicked(const std::string& id, const RectF& r) {
    const uint64_t h = hash(id);
    const bool over = interactive(r);
    if (in_.pressed && over) active_ = h;
    if (in_.released && active_ == h) {
        active_ = 0;
        return over;
    }
    return false;
}

bool Ui::doubleClicked(const RectF& r) const { return in_.doubleClick && interactive(r); }

bool Ui::button(const std::string& id, const RectF& r, const std::string& label, ButtonKind kind, wchar_t icon,
                bool enabled) {
    const bool over = enabled && interactive(r);
    const bool held = over && in_.down && active_ == hash(id);
    const bool click = enabled && clicked(id, r);
    if (over) hand_ = true;
    Rgb bg = theme::kInput, fg = theme::kText, border = theme::kBorder;
    float bgA = 1.0f;
    switch (kind) {
        case ButtonKind::Primary:
            bg = held ? theme::kAccentLo : (over ? theme::kAccentHi : theme::kAccent);
            fg = theme::kWhite;
            border = bg;
            break;
        case ButtonKind::Danger:
            bg = held ? 0x3A0A12 : (over ? 0x4A0C17 : 0x2A0A10);
            fg = theme::kAccentHi;
            border = 0x5A1020;
            break;
        case ButtonKind::Ghost:
            bg = theme::kInputHover;
            bgA = over ? 1.0f : 0.0f;
            border = over ? theme::kBorder : theme::kBg;
            fg = over ? theme::kText : theme::kDim;
            break;
        default:
            bg = held ? theme::kInput : (over ? theme::kInputHover : theme::kInput);
            border = over ? 0x444444 : theme::kBorder;
            break;
    }
    if (!enabled) {
        bg = theme::kCardHi;
        fg = theme::kMuted;
        border = theme::kBorder;
        bgA = 1.0f;
    }
    g.fillRound(r, kRadius, bg, bgA);
    if (kind != ButtonKind::Ghost || over) g.strokeRound(r, kRadius, border);
    TextStyle s;
    s.size = r.h >= 40 ? 15.0f : 13.0f;
    s.weight = kind == ButtonKind::Primary ? 600 : 500;
    s.face = r.h >= 40 ? Face::Heading : Face::Body;
    s.color = fg;
    const float tw = g.measure(label, s);
    const float iconW = icon ? s.size + 8.0f : 0.0f;
    const float total = tw + iconW;
    float x = r.x + std::max(8.0f, (r.w - total) * 0.5f);
    if (icon) {
        g.icon(icon, {x, r.y, s.size + 2.0f, r.h}, s.size, fg);
        x += iconW;
    }
    g.text(label, {x, r.y, r.right() - x - 6.0f, r.h}, s);
    return click;
}

float Ui::segmentedWidth(const std::vector<std::string>& values) {
    TextStyle s;
    float w = 0;
    for (const auto& v : values) w += g.measure(v, s) + 24.0f;
    return w;
}

int Ui::segmented(const std::string& id, const RectF& r, const std::vector<std::string>& values, int index) {
    if (values.empty()) return index;
    g.fillRound(r, kRadius, theme::kInput);
    g.strokeRound(r, kRadius, theme::kBorder);
    TextStyle s;
    s.align = Align::Center;
    float total = 0;
    std::vector<float> widths;
    for (const auto& v : values) {
        widths.push_back(g.measure(v, s) + 24.0f);
        total += widths.back();
    }
    const float extra = std::max(0.0f, (r.w - total) / static_cast<float>(values.size()));
    float x = r.x;
    int result = index;
    for (size_t i = 0; i < values.size(); ++i) {
        const RectF seg{x, r.y, widths[i] + extra, r.h};
        const bool sel = static_cast<int>(i) == index;
        const bool over = interactive(seg);
        if (over && !sel) hand_ = true;
        if (sel) {
            g.fillRound(seg.inset(2.0f), kRadius - 1.0f, theme::kAccent);
        } else if (over) {
            g.fillRound(seg.inset(2.0f), kRadius - 1.0f, theme::kInputHover);
        }
        if (clicked(id + "#" + std::to_string(i), seg)) result = static_cast<int>(i);
        s.color = sel ? theme::kWhite : (over ? theme::kText : theme::kDim);
        s.weight = sel ? 600 : 400;
        g.text(values[i], seg, s);
        x += seg.w;
    }
    return result;
}

int Ui::combo(const std::string& id, const RectF& r, const std::vector<std::string>& values, int index) {
    const uint64_t h = hash(id);
    int result = index;
    if (resultId_ == h) {
        result = resultIndex_;
        resultId_ = 0;
    }
    const bool open = openId_ == h;
    const bool over = interactive(r);
    if (over) hand_ = true;
    g.fillRound(r, kRadius, over || open ? theme::kInputHover : theme::kInput);
    g.strokeRound(r, kRadius, open ? theme::kAccent : (over ? 0x444444 : theme::kBorder));
    TextStyle s;
    s.color = theme::kText;
    const std::string cur = index >= 0 && index < static_cast<int>(values.size()) ? values[index] : std::string("-");
    g.text(cur, {r.x + 10.0f, r.y, r.w - 38.0f, r.h}, s);
    g.icon(icons::kChevronDown, {r.right() - 28.0f, r.y, 20.0f, r.h}, 10.0f, open ? theme::kAccent : theme::kDim);
    if (clicked(id, r)) {
        if (open) {
            openId_ = 0;
        } else {
            openId_ = h;
            popupAnchor_ = r;
            popupValues_ = values;
            popupIndex_ = index;
            const float ph = kRowH * static_cast<float>(values.size()) + 8.0f;
            float py = r.bottom() + 4.0f;
            if (py + ph > viewH_ - 8.0f) py = std::max(8.0f, r.y - 4.0f - ph);
            float pw = r.w;
            for (const auto& v : values) pw = std::max(pw, g.measure(v, s) + 44.0f);
            const float px = std::min(r.x, viewW_ - pw - 8.0f);
            popupRect_ = {px, py, pw, ph};
        }
        redraw_ = true;
    }
    return result;
}

bool Ui::toggle(const std::string& id, const RectF& r, bool on) {
    const RectF track{r.x, r.y + (r.h - 22.0f) * 0.5f, 44.0f, 22.0f};
    const RectF hit{r.x, r.y, std::max(44.0f, r.w), r.h};
    const bool over = interactive(hit);
    if (over) hand_ = true;
    const bool result = clicked(id, hit) ? !on : on;
    g.fillRound(track, 11.0f, on ? theme::kAccent : (over ? theme::kInputHover : theme::kInput));
    g.strokeRound(track, 11.0f, on ? theme::kAccent : 0x4A4A4A);
    const float kx = on ? track.right() - 11.0f : track.x + 11.0f;
    g.circle(kx, track.y + 11.0f, 7.0f, on ? theme::kWhite : theme::kDim);
    return result;
}

bool Ui::row(const std::string& id, const RectF& r, bool selected) {
    const bool over = interactive(r);
    if (over) hand_ = true;
    if (selected) {
        g.fill(r, theme::kAccent, 0.14f);
        g.fill({r.x, r.y, 3.0f, r.h}, theme::kAccent);
    } else if (over) {
        g.fill(r, theme::kInputHover, 0.7f);
    }
    return clicked(id, r);
}

bool Ui::chip(const std::string& id, const RectF& r, const std::string& label, bool on) {
    const bool over = interactive(r);
    if (over) hand_ = true;
    const bool result = clicked(id, r) ? !on : on;
    g.fillRound(r, r.h * 0.5f, on ? theme::kAccent : (over ? theme::kInputHover : theme::kInput), on ? 0.16f : 1.0f);
    g.strokeRound(r, r.h * 0.5f, on ? theme::kAccent : (over ? 0x444444 : theme::kBorder));
    g.icon(on ? icons::kCheck : 0xE710 /* add */, {r.x + 10.0f, r.y, 16.0f, r.h}, 11.0f, on ? theme::kAccent : theme::kMuted);
    TextStyle s;
    s.size = 12.5f;
    s.weight = on ? 600 : 400;
    s.color = on ? theme::kText : theme::kDim;
    g.text(label, {r.x + 30.0f, r.y, r.w - 38.0f, r.h}, s);
    return result;
}

Rgb Ui::swatches(const std::string& id, float x, float y, const std::vector<Rgb>& colors, Rgb current) {
    Rgb result = current;
    for (size_t i = 0; i < colors.size(); ++i) {
        const RectF r{x + i * 34.0f, y, 28.0f, 28.0f};
        const bool sel = colors[i] == current;
        const bool over = interactive(r);
        if (over) hand_ = true;
        if (sel) g.strokeRound(r.inset(-3.0f), 7.0f, theme::kWhite, 2.0f);
        else if (over) g.strokeRound(r.inset(-3.0f), 7.0f, 0x555555, 1.5f);
        g.fillRound(r, 5.0f, colors[i]);
        g.strokeRound(r, 5.0f, 0x000000, 1.0f, 0.4f);
        if (clicked(id + "#" + std::to_string(i), r)) result = colors[i];
    }
    return result;
}

void Ui::card(const RectF& r, const std::string& title, wchar_t icon) {
    g.fillRound(r, 6.0f, theme::kCard);
    g.strokeRound(r, 6.0f, theme::kBorder);
    if (title.empty()) return;
    float x = r.x + 16.0f;
    if (icon) {
        g.icon(icon, {x, r.y + 12.0f, 16.0f, 20.0f}, 14.0f, theme::kAccent);
        x += 24.0f;
    }
    TextStyle s;
    s.face = Face::Heading;
    s.size = 14.0f;
    s.weight = 600;
    s.color = theme::kText;
    g.text(title, {x, r.y + 12.0f, r.right() - x - 16.0f, 20.0f}, s);
}

void Ui::gauge(const RectF& r, float frac, Rgb c) {
    g.fillRound(r, r.h * 0.5f, theme::kInput);
    const float f = std::clamp(frac, 0.0f, 1.0f);
    if (f > 0.0f) g.fillRound({r.x, r.y, std::max(r.h, r.w * f), r.h}, r.h * 0.5f, c);
}

void Ui::badge(float x, float y, const std::string& text, Rgb bg, Rgb fg, float* width) {
    TextStyle s;
    s.size = 11.0f;
    s.weight = 700;
    s.color = fg;
    s.align = Align::Center;
    const float w = g.measure(text, s) + 14.0f;
    g.fillRound({x, y, w, 20.0f}, 3.0f, bg);
    g.text(text, {x, y, w, 20.0f}, s);
    if (width) *width = w;
}

float Ui::beginScroll(const std::string& id, const RectF& view) {
    const uint64_t h = hash(id);
    Scroll& sc = scrolls_[h];
    sc.view = view.h;
    const float maxOff = std::max(0.0f, sc.content - view.h);
    if (sc.toEnd) {
        sc.offset = maxOff;
        sc.toEnd = false;
    }
    sc.offset = std::clamp(sc.offset, 0.0f, maxOff);
    scrollStack_.push_back({h, view});
    clip_.push_back(clip_.back().intersect(view));
    g.pushClip(view);
    return sc.offset;
}

void Ui::endScroll(float contentHeight) {
    if (scrollStack_.empty()) return;
    const auto [h, view] = scrollStack_.back();
    scrollStack_.pop_back();
    clip_.pop_back();
    g.popClip();
    Scroll& sc = scrolls_[h];
    if (std::fabs(sc.content - contentHeight) > 0.5f) redraw_ = true;  // layout changed: settle next frame
    sc.content = contentHeight;
    // The wheel moves the innermost area under the mouse that can still scroll (inner areas end first).
    const float maxOff = std::max(0.0f, contentHeight - view.h);
    if (in_.wheel != 0.0f && maxOff > 0.0f && interactive(view)) {
        sc.offset = std::clamp(sc.offset - in_.wheel * 60.0f, 0.0f, maxOff);
        in_.wheel = 0.0f;
        redraw_ = true;
    }
    if (contentHeight > view.h + 1.0f) {
        const float barH = std::max(30.0f, view.h * view.h / contentHeight);
        const float y = view.y + (view.h - barH) * std::clamp(sc.offset / maxOff, 0.0f, 1.0f);
        g.fillRound({view.right() - 5.0f, y, 3.0f, barH}, 1.5f, 0x505050);
    }
}

void Ui::scrollToEnd(const std::string& id) { scrolls_[hash(id)].toEnd = true; }

void Ui::endFrame() {
    if (in_.released) active_ = 0;
    if (!openId_) return;
    // Drop-down list, drawn above everything else.
    g.fillRound({popupRect_.x + 2, popupRect_.y + 4, popupRect_.w, popupRect_.h}, 6.0f, 0x000000, 0.5f);
    g.fillRound(popupRect_, 6.0f, 0x1E1E1E);
    g.strokeRound(popupRect_, 6.0f, 0x3A3A3A);
    TextStyle s;
    for (size_t i = 0; i < popupValues_.size(); ++i) {
        const RectF item{popupRect_.x + 4.0f, popupRect_.y + 4.0f + kRowH * i, popupRect_.w - 8.0f, kRowH};
        const bool over = item.contains(in_.mx, in_.my);
        const bool sel = static_cast<int>(i) == popupIndex_;
        if (over) {
            hand_ = true;
            g.fillRound(item, 4.0f, theme::kInputHover);
        }
        if (sel) g.fillRound({item.x + 2, item.y + 8, 3.0f, item.h - 16}, 1.5f, theme::kAccent);
        s.color = sel ? theme::kText : (over ? theme::kText : theme::kDim);
        s.weight = sel ? 600 : 400;
        g.text(popupValues_[i], {item.x + 14.0f, item.y, item.w - 20.0f, item.h}, s);
        if (over && in_.released) {
            resultId_ = openId_;
            resultIndex_ = static_cast<int>(i);
            openId_ = 0;
            redraw_ = true;
            break;
        }
    }
}

}  // namespace gfg::gui
