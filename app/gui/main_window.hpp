#pragma once
// GarlyFG main window: a sidebar with the pages, a header with the state and a status bar with the last log line.
// Pages: Oyun Modu (pick a window, live numbers and graphs), Ayarlar (with the FPS counter designer), Profiller,
// Telemetri (game mode measurements), Sistem (the PC's parts), Günlük.

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

#include "app.hpp"
#include "gui/gfx.hpp"
#include "gui/telemetry.hpp"
#include "gui/ui.hpp"
#include "system_inventory.hpp"

namespace gfg::live {
class CounterRenderer;
}

namespace gfg::gui {

// Log line colour: HATA red, UYARI amber, others dim.
Rgb logLineColor(const std::string& s);

enum class Page { Game, Settings, Profiles, Telemetry, System, Log, Count };

class MainWindow {
public:
    explicit MainWindow(app::App& app);
    ~MainWindow();
    int run(int showCmd);  // window + message loop until closed
    // Offscreen screenshot of a page (--ui-test).
    bool screenshot(Page page, int widthDip, int heightDip, const std::wstring& pngPath);
    void sample(double now);  // telemetry, once per second while game mode runs
    Telemetry& telemetry() { return telemetry_; }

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
    float counterDesigner(const RectF& r);
#if defined(GARLYFG_HAS_LIVE)
    float hotkeySettings(const RectF& r);  // Ayarlar > Kısayollar
#endif  // Ayarlar > FPS sayacı; returns its height
    float pageProfiles(const RectF& r);
    float pageTelemetry(const RectF& r);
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
    void graph(const RectF& r, const std::string& title, const std::vector<std::vector<float>>& series,
               const std::vector<Rgb>& colors, const std::vector<std::string>& names, float maxValue,
               const std::string& unit, float budgetLine = 0.0f, int capacity = 60);
    // Telemetry chart card: title, current value, chart, min / avg / max footer.
    void telemetryCard(const RectF& r, const std::string& title, const std::string& unit, Telemetry::Field main,
                       Telemetry::Field second, Rgb mainColor, float step, Telemetry::Field budget = nullptr);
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
    double lastDraw_ = 0;  // time of the last drawn frame (frame cap)

    // Game page
    uintptr_t pickHwnd_ = 0;
    double lastWindowScan_ = 0;
    // Profiles page
    int profSel_ = 0;
    bool profDeleteArmed_ = false;
    // Telemetry page
    Telemetry telemetry_;
    int telemetryRange_ = 1;  // 0: 1 min, 1: 5 min, 2: 30 min, 3: all
    // System page
    app::SystemInventory inventory_;
    bool inventoryRead_ = false;
    // FPS counter preview (same renderer as the overlay)
    std::unique_ptr<live::CounterRenderer> counterPreview_;
    std::vector<std::string> fonts_;  // installed choices for the counter
    std::string lastDiag_;
    size_t lastLogCount_ = 0;
};

}  // namespace gfg::gui
