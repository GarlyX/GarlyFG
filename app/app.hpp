#pragma once

#include <algorithm>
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

#if defined(_WIN32)
#include <windows.h>
#endif

namespace gfg::app {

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
    CounterStyle counterStyle;  // from --config (font, colours, items); corner / scale / detail above win
    double targetFps = 0.0;
    bool anyArgs = false;
#if defined(GARLYFG_HAS_LIVE)
    LatencyMode latency = LatencyMode::Auto;
#endif
    double seconds = 0.0;
};

bool parseCli(int argc, char** argv, CliOptions& o, std::string& err);
const char* helpText();  // the --help text (tests compare it with parseCli)
void printHelp();
int runHeadless(const CliOptions& o);
int runUiTest(const CliOptions& cli);       // gui/main_window.cpp
int runInteractive(const CliOptions& cli);  // gui/main_window.cpp
#if defined(GARLYFG_HAS_LIVE)
int runListWindows();
int runMeasureFps(const CliOptions& o);
int runCapture(const CliOptions& o);
#endif

std::string fmt(const char* f, double v);
// In-game shortcuts: "Ctrl+Alt+G" <-> RegisterHotKey modifiers (MOD_ALT 1, MOD_CONTROL 2, MOD_SHIFT 4) + virtual key.
bool parseHotkey(const std::string& text, unsigned& mods, unsigned& vk);
std::string hotkeyName(unsigned mods, unsigned vk);
const std::vector<std::string>& hotkeyChoices();  // [0] = "Kapalı"
int hotkeyChoiceIndex(const std::string& name);   // -1: not in the list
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
    // keys: "Ctrl+Alt+G" form per Kind (Toggle, Multiplier, Counter); "" = not registered.
    void start(const std::string (&keys)[3]);
    void stop();
    bool poll(Event& e);
    bool toggleRegistered() const { return okToggle_; }
    bool multiplierRegistered() const { return okMult_; }
    bool counterRegistered() const { return okCounter_; }

private:
    std::thread thread_;
    std::atomic<DWORD> tid_{0};
    std::atomic<bool> ready_{false}, okToggle_{false}, okMult_{false}, okCounter_{false};
    unsigned mods_[3] = {}, vks_[3] = {};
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
// Overlay counter style stored in the settings, and back (keeps counterCorner / counterScale / counterDetail in step).
CounterStyle counterStyleOf(const AppSettings& settings);
void applyCounterStyle(AppSettings& settings, const CounterStyle& style);
// The style a command line run uses: --config style with the explicit --counter-* options on top.
CounterStyle counterStyleOf(const CliOptions& cli);

// Application state and actions behind the GUI: settings, game mode, demo, tests, profiles and the log.
// The GUI (gui/main_window.cpp) only draws this state and calls the actions.
class App {
public:
    explicit App(const CliOptions& cli, bool loadSaved = false);
    ~App();

    void tick(double now);
    void log(const std::string& s);
    std::vector<std::string> logLines(size_t maxLines) const;  // newest last
    bool consumeFirstRun();  // true once after the first start (no settings file yet)

    // Settings: options_ is the presentation view of settings_; changes are saved and applied at once.
    const std::vector<Option>& options() const { return options_; }
    void changeOption(int opt, int dir);
    void setOption(int opt, int index);
    bool advanced() const { return advanced_; }
    void setAdvanced(bool on);
    int visibleOptCount() const;
    int multiplier() const;
    bool adaptiveMode() const;
    const std::vector<AdapterInfo>& adapters() const { return adapters_; }
    // In-game FPS counter look; applied to a running game mode at once.
    CounterStyle counterStyle() const;
    void setCounterStyle(const CounterStyle& style);

    // Synthetic demo (engine self-check of --ui-test).
    DemoRunner& demo();
    void startDemo();
    void setPreviewSize(int w, int h);
    const PreviewFrame& previewFrame() const { return current_; }
    double effectiveFps() const { return effectiveFps_; }
    int shownFrames() const { return shown_; }
    std::vector<float> demoHistory() const { return {history_.begin(), history_.end()}; }
    DemoConfig currentConfig() const;
    double slowmoFactor() const;

    bool liveRunning() const;
#if defined(GARLYFG_HAS_LIVE)
    // Game mode
    void refreshWindows();
    const std::vector<CaptureWindowInfo>& windows() const { return windows_; }
    int suggestedWindow() const { return suggested_; }  // -1: no window looks like a game
    static int guessGameWindow(const std::vector<CaptureWindowInfo>& list);
    void startLive(uintptr_t hwnd, const std::string& title);
    void stopLive();
    LiveStats liveStats() const { return live_.stats(); }
    const std::string& liveTitle() const { return liveTitle_; }
    const std::string& liveProcess() const { return liveProcess_; }
    bool autoStart() const { return autoStart_; }
    void toggleAutoStart();
    std::vector<float> liveHistory() const { return {liveHistory_.begin(), liveHistory_.end()}; }
    void launchTestGame();
    bool testGameStarting() const { return testGameLaunched_ > 0.0; }
    // In-game shortcuts: 0 Frame Gen on/off, 1 multiplier, 2 counter. name "" = off.
    const std::string& hotkeyName(int i) const { return settings_.hotkeys[std::clamp(i, 0, 2)]; }
    void setHotkey(int i, const std::string& name);
    bool hotkeyRegistered(int i) const {
        return i == 0 ? hotkeys_.toggleRegistered() : i == 1 ? hotkeys_.multiplierRegistered() : hotkeys_.counterRegistered();
    }
    bool hotkeyToggle() const { return hotkeys_.toggleRegistered(); }
    bool hotkeyMultiplier() const { return hotkeys_.multiplierRegistered(); }
    bool hotkeyCounter() const { return hotkeys_.counterRegistered(); }

    // Per-game profiles in %APPDATA%/GarlyFG/profiller.
    struct ProfileEntry {
        std::string exe;      // file name without .ini
        std::string summary;  // "3x · Dengeli"
        bool autoStart = false;
    };
    void refreshProfiles();
    const std::vector<ProfileEntry>& profiles() const { return profileList_; }
    void loadProfile(int i);
    void writeProfile(int i);
    void toggleProfileAutoStart(int i);
    void deleteProfile(int i);

    const SystemHints& hints() const { return hints_; }
    void refreshHints();
#endif

private:
    void buildOptions(const CliOptions& cli);
    double baseFps() const;
    FGSettings currentSettings() const;
    void saveSettings() const;
    void saveProfile() const;
    void writeSettings(const std::string& path, bool profile) const;
    void loadSettings();
    void loadSettingsFrom(const std::string& path);

#if defined(GARLYFG_HAS_LIVE)
    void handleHotkey(const HotkeyListener::Event& e);
    void registerHotkeys();  // (re)registers settings_.hotkeys and logs which ones another program holds

    LiveSession live_;
    HotkeyListener hotkeys_;
    std::vector<CaptureWindowInfo> windows_;
    int suggested_ = -1;
    double testGameLaunched_ = 0.0;  // test game started, waiting for its window
    uintptr_t liveHwnd_ = 0;
    std::string liveTitle_;
    std::string autoSuppress_;
    double lastAutoScan_ = 0.0;
    std::vector<ProfileEntry> profileList_;
    SystemHints hints_;
    std::string lastLiveError_, lastLiveWarning_;
    std::string lastLiveStatus_;
    double liveStatusSince_ = 0.0;
    bool liveStallReported_ = false;
    uint64_t lastLiveReal_ = 0;
    std::deque<float> liveHistory_;
#endif
    bool firstRun_ = false;
    std::string liveProcess_;  // game of the running / last game mode session (profile name)
    bool autoStart_ = false;

    std::vector<AdapterInfo> adapters_;
    std::vector<Option> options_;  // presentation-only view of settings_
    AppSettings settings_;
    bool advanced_ = false;

    DemoRunner demo_;
    PreviewFrame current_;
    int previewW_ = 640, previewH_ = 360;
    double nextShow_ = 0;
    int shown_ = 0;
    int underflows_ = 0;
    double fpsWindowStart_ = 0;
    int fpsWindowFrames_ = 0;
    double effectiveFps_ = 0;
    int lastReal_ = -1;
    std::deque<float> history_;
    std::string lastError_;


    mutable std::mutex logMutex_;
    std::deque<std::string> logs_;
    std::FILE* logFile_ = nullptr;
    double logStart_ = nowSeconds();
};

}  // namespace gfg::app
