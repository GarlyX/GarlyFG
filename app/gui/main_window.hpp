#pragma once
// GarlyFG main window: a sidebar with the pages, a header with the state and a status bar with the last log line.
// Pages: Oyun Modu (pick a window, live numbers and graphs), Ayarlar, Profiller, Demo ve Test, Sistem, Günlük.

#include <windows.h>

#include <deque>
#include <string>
#include <vector>

#include "app.hpp"
#include "gui/gfx.hpp"
#include "gui/ui.hpp"

namespace gfg::gui {

// Log line colour: HATA red, UYARI amber, others dim.
Rgb logLineColor(const std::string& s);

enum class Page { Game, Settings, Profiles, Demo, System, Log, Count };

class MainWindow {
public:
    explicit MainWindow(app::App& app);
    int run(int showCmd);  // window + message loop until closed
    // Offscreen screenshot of a page (--ui-test).
    bool screenshot(Page page, int widthDip, int heightDip, const std::wstring& pngPath);
    void sample(double now);  // live graph histories, 4 samples per second

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    void frame();      // tick-independent drawing of one frame
    double nextTimeout() const;

    void drawHeader(const RectF& r);
    void drawSidebar(const RectF& r);
    void drawStatusBar(const RectF& r);
    float pageGame(const RectF& r);
    float pageGameIdle(const RectF& r);
    float pageGameLive(const RectF& r);
    float pageSettings(const RectF& r);
    float pageProfiles(const RectF& r);
    float pageDemo(const RectF& r);
    float pageSystem(const RectF& r);
    float pageLog(const RectF& r);
    float quickSettings(const RectF& r);  // returns its height
    // One option row: label + help on the left, the control on the right. Returns the row height.
    float optionRow(int opt, float x, float y, float w);
    float optionControl(int opt, const RectF& r);
    void pageTitle(const RectF& r, const std::string& title, const std::string& subtitle);
    void statTile(const RectF& r, const std::string& label, const std::string& value, const std::string& unit,
                  Rgb valueColor);
    void kv(float x, float& y, float w, const std::string& key, const std::string& value, Rgb color = theme::kText);
    void graph(const RectF& r, const std::string& title, const std::vector<const std::deque<float>*>& series,
               const std::vector<Rgb>& colors, const std::vector<std::string>& names, float maxValue,
               const std::string& unit, float budgetLine = 0.0f);
    void setPage(Page p);
    void openPath(const std::string& path);

    app::App& app_;
    Gfx g_;
    Ui ui_{g_};
    Input input_;
    HWND hwnd_ = nullptr;
    float viewW_ = 1280, viewH_ = 800;
    Page page_ = Page::Game;
    bool dirty_ = true;
    bool timerRes_ = false;

    // Game page
    uintptr_t pickHwnd_ = 0;
    double lastWindowScan_ = 0;
    // Profiles page
    int profSel_ = 0;
    bool profDeleteArmed_ = false;
    // Live graphs (sampled 4x per second, 60 s)
    std::deque<float> realFps_, outFps_, workMs_;
    double lastSample_ = 0;
    std::string lastDiag_;
    size_t lastLogCount_ = 0;
};

}  // namespace gfg::gui
