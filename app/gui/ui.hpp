#pragma once
// Immediate mode widgets of the GUI (buttons, segmented choices, drop-downs, switches, list rows, scroll areas) and
// the colour theme. The palette follows OCCT: near-black surfaces, light grey text and a red accent.

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "gui/gfx.hpp"

namespace gfg::gui {

namespace theme {
inline constexpr Rgb kBg = 0x121212;        // window background
inline constexpr Rgb kSidebar = 0x0B0B0B;   // navigation column, header
inline constexpr Rgb kCard = 0x1A1A1A;      // panels
inline constexpr Rgb kCardHi = 0x202020;    // panel hover / table stripes
inline constexpr Rgb kBorder = 0x2A2A2A;
inline constexpr Rgb kInput = 0x252525;     // controls
inline constexpr Rgb kInputHover = 0x303030;
inline constexpr Rgb kText = 0xEDEDED;
inline constexpr Rgb kDim = 0x9C9C9C;
inline constexpr Rgb kMuted = 0x676767;
inline constexpr Rgb kAccent = 0xFF002B;    // OCCT red
inline constexpr Rgb kAccentHi = 0xFF3352;
inline constexpr Rgb kAccentLo = 0xB3001E;
inline constexpr Rgb kGood = 0x2BD67B;
inline constexpr Rgb kWarn = 0xFFB02E;
inline constexpr Rgb kBad = 0xFF4D61;
inline constexpr Rgb kWhite = 0xFFFFFF;
}  // namespace theme

// Segoe Fluent Icons / Segoe MDL2 Assets code points.
namespace icons {
inline constexpr wchar_t kGame = 0xE7FC;
inline constexpr wchar_t kSettings = 0xE713;
inline constexpr wchar_t kProfiles = 0xE8F1;
inline constexpr wchar_t kDemo = 0xE9D9;
inline constexpr wchar_t kSystem = 0xE7F4;
inline constexpr wchar_t kLog = 0xE8A5;
inline constexpr wchar_t kPlay = 0xE768;
inline constexpr wchar_t kStop = 0xE71A;
inline constexpr wchar_t kPause = 0xE769;
inline constexpr wchar_t kRefresh = 0xE72C;
inline constexpr wchar_t kChevronDown = 0xE70D;
inline constexpr wchar_t kCheck = 0xE73E;
inline constexpr wchar_t kCancel = 0xE711;
inline constexpr wchar_t kWarning = 0xE7BA;
inline constexpr wchar_t kInfo = 0xE946;
inline constexpr wchar_t kDelete = 0xE74D;
inline constexpr wchar_t kSave = 0xE74E;
inline constexpr wchar_t kDownload = 0xE896;
inline constexpr wchar_t kFolder = 0xE8B7;
inline constexpr wchar_t kSpeed = 0xEC4A;
inline constexpr wchar_t kKeyboard = 0xE765;
inline constexpr wchar_t kGpu = 0xE950;
inline constexpr wchar_t kChart = 0xE9D2;
inline constexpr wchar_t kFlash = 0xE945;
inline constexpr wchar_t kWindow = 0xE737;
inline constexpr wchar_t kCpu = 0xE950;
inline constexpr wchar_t kGraphicsCard = 0xF211;
inline constexpr wchar_t kMemory = 0xE964;
inline constexpr wchar_t kBoard = 0xEEA1;
inline constexpr wchar_t kDisk = 0xEDA2;
inline constexpr wchar_t kMonitor = 0xE7F4;
inline constexpr wchar_t kWindows = 0xE770;
inline constexpr wchar_t kFont = 0xE8D2;
inline constexpr wchar_t kPalette = 0xE790;
}  // namespace icons

struct Input {
    float mx = -1, my = -1;  // DIPs, -1: outside the window
    bool down = false;       // left button held
    bool pressed = false;    // went down since the last frame
    bool released = false;   // went up since the last frame
    bool doubleClick = false;
    float wheel = 0;         // notches, positive = away from the user
    bool escape = false;
};

enum class ButtonKind { Primary, Secondary, Ghost, Danger };

class Ui {
public:
    explicit Ui(Gfx& g) : g(g) {}
    Gfx& g;

    void beginFrame(const Input& in, float viewW, float viewH);
    void endFrame();  // draws open pop-ups; call last
    bool wantHand() const { return hand_; }
    bool wantRedraw() const { return redraw_; }
    const Input& input() const { return in_; }

    bool hover(const RectF& r) const;
    bool clicked(const std::string& id, const RectF& r);  // released over r after being pressed on r
    bool doubleClicked(const RectF& r) const;

    bool button(const std::string& id, const RectF& r, const std::string& label, ButtonKind kind = ButtonKind::Secondary,
                wchar_t icon = 0, bool enabled = true);
    int segmented(const std::string& id, const RectF& r, const std::vector<std::string>& values, int index);
    int combo(const std::string& id, const RectF& r, const std::vector<std::string>& values, int index);
    bool toggle(const std::string& id, const RectF& r, bool on);  // switch, returns the new state
    bool row(const std::string& id, const RectF& r, bool selected);  // list row: hover / selection, returns click
    // Toggle chip (label with a check mark when on); returns the new state.
    bool chip(const std::string& id, const RectF& r, const std::string& label, bool on);
    // Row of colour swatches; returns the chosen colour.
    Rgb swatches(const std::string& id, float x, float y, const std::vector<Rgb>& colors, Rgb current);
    void card(const RectF& r, const std::string& title = {}, wchar_t icon = 0);
    void gauge(const RectF& r, float frac, Rgb c);
    void badge(float x, float y, const std::string& text, Rgb bg, Rgb fg = theme::kWhite, float* width = nullptr);

    // Scroll area: draw the content at y - offset between begin and end; end gets the content height.
    float beginScroll(const std::string& id, const RectF& view);
    void endScroll(float contentHeight);
    void scrollToEnd(const std::string& id);

    // Segmented control width for these values (chooses segmented vs. drop-down).
    float segmentedWidth(const std::vector<std::string>& values);

private:
    static uint64_t hash(const std::string& s);
    bool interactive(const RectF& r) const;

    Input in_;
    float viewW_ = 0, viewH_ = 0;
    uint64_t active_ = 0;  // id pressed and still held
    bool hand_ = false, redraw_ = false;
    std::vector<RectF> clip_;

    // drop-down pop-up
    uint64_t openId_ = 0;
    RectF popupRect_, popupAnchor_;
    std::vector<std::string> popupValues_;
    int popupIndex_ = 0;
    bool popupCapture_ = false;
    uint64_t resultId_ = 0;
    int resultIndex_ = -1;

    struct Scroll {
        float offset = 0, content = 0, view = 0;
        bool toEnd = false;
    };
    std::unordered_map<uint64_t, Scroll> scrolls_;
    std::vector<std::pair<uint64_t, RectF>> scrollStack_;
};

}  // namespace gfg::gui
