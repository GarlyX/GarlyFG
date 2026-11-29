#pragma once

#include <atomic>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "demo_runner.hpp"
#include "settings_state.hpp"
#include "garlyfg/garlyfg.hpp"
#if defined(GARLYFG_HAS_LIVE)
#include "garlyfg/live.hpp"
#endif
#include "tui/canvas.hpp"
#include "tui/terminal.hpp"

#if defined(_WIN32)
#include <windows.h>
#endif

namespace gfg::app {

using namespace gfg::tui;

struct CliOptions {
    bool help = false;
    bool diag = false;
    bool crashTest = false;
    bool headless = false;
    bool uiTest = false;
    int frames = 120;
    FGSettings settings;
    SceneType scene = SceneType::Objects;
    double fps = 30.0;
    int width = 1280, height = 720;
    std::string capture;
    std::string configFile;
    bool listWindows = false;
    double maxRatio = 8.0;   // --max-ratio: adaptive mode, at most this many output frames per real frame
    std::string measureFps;  // --measure-fps "title": the game's own FPS, no frame generation
    bool alwaysShow = false;
    bool noCounter = false;
    bool syncGpu = false;
    int vblankLock = -1;
    int hdr = -1;
    int captureApi = 0;
    bool powerSaver = false;
    int counterCorner = 0;
    double counterScale = 1.0;
    bool counterDetail = false;
    double targetFps = 0.0;
    bool anyArgs = false;
#if defined(GARLYFG_HAS_LIVE)
    LatencyMode latency = LatencyMode::Auto;
#endif
    double seconds = 0.0;
};

bool parseCli(int argc, char** argv, CliOptions& o, std::string& err);
void printHelp();
int runHeadless(const CliOptions& o);
int runUiTest(const CliOptions& cli);
int runInteractive(const CliOptions& cli);
#if defined(GARLYFG_HAS_LIVE)
int runListWindows();
int runMeasureFps(const CliOptions& o);
int runCapture(const CliOptions& o);
#endif

std::string fmt(const char* f, double v);
std::string warningKind(const std::string& w);
std::string formatBytes(uint64_t b);
std::string settingsPath();
std::string profilePath(const std::string& exe);
bool fileExists(const std::string& p);

enum Opt {
    kMultiplier, kQuality, kFlow, kLatency, kCounter, kSceneDetect, kAdapter,
    kBackend, kScene, kFps, kRes, kSlowmo, kHud, kFallback, kCaptureApi, kNeural, kPower, kCounterPos, kTarget,
    kOptCount
};
// "Hedef FPS" values for Çarpan = "Ekrana uyarla": -1 = the display refresh.
constexpr double kTargetChoices[] = {-1.0, 60.0, 90.0, 100.0, 120.0, 144.0, 165.0, 240.0};
constexpr int kTargetChoiceCount = static_cast<int>(sizeof(kTargetChoices) / sizeof(kTargetChoices[0]));
inline int targetChoiceIndex(double fps) {
    for (int i = 0; i < kTargetChoiceCount; ++i)
        if (kTargetChoices[i] == fps) return i;
    return 0;
}
constexpr int kBasicOptCount = 7;
extern const char* const kOptKeys[kOptCount];

#if defined(_WIN32)
class HotkeyListener {
public:
    enum class Kind { Toggle, Multiplier, Counter };
    struct Event {
        Kind kind;
        HWND foreground;
    };

    ~HotkeyListener() { stop(); }
    void start();
    void stop();
    bool poll(Event& e);
    bool toggleRegistered() const { return okToggle_; }
    bool multiplierRegistered() const { return okMult_; }
    bool counterRegistered() const { return okCounter_; }

private:
    std::thread thread_;
    std::atomic<DWORD> tid_{0};
    std::atomic<bool> ready_{false}, okToggle_{false}, okMult_{false}, okCounter_{false};
    std::mutex mutex_;
    std::deque<Event> events_;
};
#endif

struct Option {
    const char* label;
    std::vector<std::string> values;
    int index = 0;
};

bool writeSettingsFile(const std::string& path, const std::vector<Option>& options, bool advanced, bool autoStart,
                       bool profile);
bool readSettingsFile(const std::string& path, std::vector<Option>& options, bool& advanced, bool& autoStart);
bool writeSettingsState(const std::string& path, const AppSettings& settings, bool profile);
bool readSettingsState(const std::string& path, AppSettings& settings);
AppSettings settingsFromOptions(const CliOptions& cli, const std::vector<Option>& options,
                                const std::vector<AdapterInfo>& adapters);
void syncOptionsFromSettings(const AppSettings& settings, std::vector<Option>& options,
                             const std::vector<AdapterInfo>& adapters);
void updateSettingFromOption(AppSettings& settings, int option, const std::vector<Option>& options,
                             const std::vector<AdapterInfo>& adapters);
void applySettingsToCli(const AppSettings& settings, CliOptions& cli);

class App {
public:
    explicit App(const CliOptions& cli, bool loadSaved = false);
    ~App();
    bool quit() const;

#if defined(GARLYFG_HAS_LIVE)
    void openPicker();
    static int guessGameWindow(const std::vector<CaptureWindowInfo>& list);
    void startLive(uintptr_t hwnd, const std::string& title);
    void stopLive();
    void handleHotkey(const HotkeyListener::Event& e);
    bool handlePickerKey(const KeyEvent& ev);
    void openProfiles();
    bool handleProfilesKey(const KeyEvent& ev);
#endif
    bool liveRunning() const;

    void handleKey(const KeyEvent& ev);
    void startDemo();
    void tick(double now);
    void draw(Canvas& c);
    void log(const std::string& s);
    DemoRunner& demo();

#if defined(GARLYFG_HAS_LIVE)
    void testOpenPicker();
    void testClosePicker();
    void testWizard(bool on);
    void testProfiles(bool on);
#endif

private:
    void buildOptions(const CliOptions& cli);
    double slowmoFactor() const;
    double baseFps() const;
    int multiplier() const;
    bool adaptiveMode() const;
    FGSettings currentSettings() const;
    DemoConfig currentConfig() const;
    void changeOption(int opt, int dir);
    int visibleOptCount() const;
    void saveSettings() const;
    void saveProfile() const;
    void writeSettings(const std::string& path, bool profile) const;
    void loadSettings();
    void loadSettingsFrom(const std::string& path);
    void toggleDemo();
    bool taskBusy();
    void runBenchmark();
    void runQuality();

    void drawTitle(Canvas& c, int W);
    void drawSettings(Canvas& c, int x, int y, int w, int h);
    void drawAdapters(Canvas& c, int x, int y, int w, int h);
    void drawPreview(Canvas& c, int x, int y, int w, int h);
    void drawStats(Canvas& c, int x, int y, int w, int h);
    void drawLog(Canvas& c, int x, int y, int w, int h);
    void drawHelp(Canvas& c, int y, int W);
#if defined(GARLYFG_HAS_LIVE)
    void drawWizard(Canvas& c, int x, int y, int w, int h);
    void drawPicker(Canvas& c, int x, int y, int w, int h);
    void drawLive(Canvas& c, int x, int y, int w, int h);
    void drawLiveStats(Canvas& c, int x, int y, int w, int h);
    void drawProfiles(Canvas& c, int x, int y, int w, int h);
#endif

#if defined(GARLYFG_HAS_LIVE)
    LiveSession live_;
    HotkeyListener hotkeys_;
    bool picker_ = false;
    std::vector<CaptureWindowInfo> windows_;
    int pickSel_ = 0;
    double testGameLaunched_ = 0.0;  // T in the picker: fg_testwindow started, waiting for its window
    void launchTestGame();
    uintptr_t liveHwnd_ = 0;
    std::string liveTitle_;
    std::string liveProcess_;
    bool autoStart_ = false;
    std::string autoSuppress_;
    double lastAutoScan_ = 0.0;
    bool wizard_ = false;
    // Profile manager (L): per-game profiles in %APPDATA%/GarlyFG/profiller.
    struct ProfileEntry {
        std::string exe;      // file name without .ini
        std::string summary;  // "3x · Dengeli"
        bool autoStart = false;
    };
    bool profiles_ = false;
    std::vector<ProfileEntry> profileList_;
    int profSel_ = 0;
    bool profDeleteArmed_ = false;
    SystemHints hints_;
    std::string lastLiveError_, lastLiveWarning_;
    std::string lastLiveStatus_;
    double liveStatusSince_ = 0.0;
    bool liveStallReported_ = false;
    uint64_t lastLiveReal_ = 0;
    std::deque<float> liveHistory_;
#endif

    std::vector<AdapterInfo> adapters_;
    std::vector<Option> options_;  // presentation-only view of settings_
    AppSettings settings_;
    int selected_ = 0;
    bool advanced_ = false;
    bool quit_ = false;
    bool paused_ = false;

    DemoRunner demo_;
    PreviewFrame current_;
    int previewW_ = 64, previewH_ = 36;
    double nextShow_ = 0;
    int shown_ = 0;
    int underflows_ = 0;
    double fpsWindowStart_ = 0;
    int fpsWindowFrames_ = 0;
    double effectiveFps_ = 0;
    int lastReal_ = -1;
    std::deque<float> history_;
    std::string lastError_;

    std::thread task_;
    std::atomic<bool> taskBusy_{false};

    std::mutex logMutex_;
    std::deque<std::string> logs_;
    std::FILE* logFile_ = nullptr;
    double logStart_ = nowSeconds();
};

}  // namespace gfg::app
