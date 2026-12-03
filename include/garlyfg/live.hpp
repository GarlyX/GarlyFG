#pragma once
// Live mode (Windows, D3D11 backend): capture a game window with Windows.Graphics.Capture,
// generate frames on the GPU and present them in a click-through overlay on top of the game.
//
//   capture (WGC, BGRA texture) -> D3D11Interpolator::pushTexture -> interpolate x (m-1)
//        -> FramePacer schedule -> DirectComposition overlay Present
//
// The whole pipeline runs on one background thread with a single D3D11 device (zero copy
// except the capture -> internal texture copy).

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "garlyfg/counter_style.hpp"
#include "garlyfg/settings.hpp"

namespace gfg {

struct CaptureWindowInfo {
    uintptr_t hwnd = 0;
    std::string title;
    std::string process;  // executable file name
    int width = 0, height = 0;  // restored size for a minimized window
    bool minimized = false;     // game mode waits until it is restored
};

// Visible top-level windows that can be captured (excludes this process, tool / cloaked windows; minimized ones are
// included with minimized = true).
std::vector<CaptureWindowInfo> listCaptureWindows();
// First window whose title contains `needle` (case-insensitive ASCII). hwnd == 0 if none.
CaptureWindowInfo findCaptureWindow(const std::string& needle);
bool liveModeSupported(std::string* reason);

// --- Phase 18 helpers (game profiles, auto start, first-run hints) ---
std::string windowProcessName(uintptr_t hwnd);  // executable file name of the window's process
uintptr_t foregroundWindow();
CaptureWindowInfo windowInfo(uintptr_t hwnd);   // title / process / size of one window
struct SystemHints {
    std::string displayGpu;   // GPU that drives the primary monitor
    bool nvidia = false;
    int hags = -1;            // -1 unknown, 0 off, 1 on
    double refreshHz = 0;     // primary monitor
    bool hdr = false;         // Windows HDR on the primary monitor
    // Variable refresh rate (G-SYNC / FreeSync): the driver supports tearing (VRR capable) presentation, and the
    // Windows "Variable refresh rate" graphics setting for windowed games (-1 unknown, 0 off, 1 on).
    bool tearing = false;
    int windowedVrr = -1;
};
SystemHints querySystemHints();
// Value of VRROptimizeEnable in the DirectXUserGlobalSettings registry string ("A=1;B=0;"): -1 if absent.
int parseVrrOptimize(const std::string& globalSettings);

// Trade-off between input-to-photon latency and cadence smoothness.
enum class LatencyMode {
    Low,       // frames leave as soon as possible, cadence follows game jitter more
    Balanced,
    Smooth,    // evenly spaced output, may queue up to one game frame
    Ultra,     // extrapolation (Phase 14): the real frame is shown at once, generated frames predict ahead
    Auto,      // default: interpolation like Low (extrapolation only in Ultra; GARLYFG_LATENCY_BUDGET=1 for tests)
};
const char* toString(LatencyMode m);

// Creates game mode's D3D11 device for the adapter (kAdapterAuto = -1: automatic) ahead of time. Creating it while a
// game fills the GPU waited 4-9 s and more inside NVIDIA's capture hook (nvspcap64.dll); a session reuses this
// device. Call once at launch, from a background thread (it may itself wait).
void prewarmLiveDevice(int adapterIndex);
double latencyBias(LatencyMode m);  // FramePacer latency bias for the mode

struct LiveConfig {
    FGSettings settings;        // multiplier, quality, adapter, scene-cut options (backend is forced to D3D11)
    uintptr_t hwnd = 0;         // target window
    LatencyMode latency = LatencyMode::Auto;
    // Refresh-locked pacing (Phase 11, experimental): 1 = on, otherwise off (measured to cost frames today).
    int vblankLock = -1;
    // Target-FPS (adaptive) frame generation (Phase 10): 0 = fixed multiplier, < 0 = display refresh rate,
    // > 0 = that output rate. The multiplier then becomes fractional (e.g. 47 -> 200 FPS = 4.26x).
    double targetFps = 0.0;
    double maxRatio = 8.0;      // adaptive mode: at most this many output frames per real frame
    // Capture backend (Phase 12): 0 = automatic (Windows.Graphics.Capture, DXGI if WGC fails), 1 = WGC,
    // 2 = DXGI Desktop Duplication (overlay is excluded from capture; WGC fallback if unavailable).
    int captureApi = 0;
    // HDR (Phase 13): -1 = follow the monitor (HDR on -> scRGB capture / processing / overlay), 0 = SDR, 1 = HDR.
    int hdr = -1;
    // Power saver: Performance preset on an integrated FG GPU, flow scale drops at a lower GPU load,
    // adaptive output capped at 120 FPS. For laptops / battery.
    bool powerSaver = false;
    bool asyncGpu = true;       // don't wait for the GPU between stages (timings sampled every 30 frames)
    bool alwaysShow = false;    // show the overlay even when the game is not the foreground window
    bool showCounter = true;    // draw the FPS counter in the overlay (in-game FPS tools only see the game)
    CounterStyle counter;       // its corner, size, font, colours and items
};

struct LiveStats {
    bool running = false;
    std::string status;         // human readable state (Turkish)
    std::string error;
    std::string warning;        // actionable hint when output falls short (e.g. driver frame cap)
    std::string device;
    std::string target;
    int width = 0, height = 0;  // captured content size
    double captureFps = 0;      // real frames per second delivered by the game
    double outputFps = 0;       // presents per second that reached the screen (0 while the overlay is hidden)
    double refreshHz = 0;       // display refresh rate (DWM)
    double targetFps = 0;       // adaptive mode output target (0 = fixed multiplier)
    double ratio = 0;           // output frames per real frame (multiplier or fractional)
    double motionMs = 0;        // GPU motion estimation per real frame
    double interpMs = 0;        // GPU interpolation per generated frame
    double latencyMs = 0;       // arrival of a real frame -> its presentation (pacer schedule), last 1 s average
    double displayLatencyMs = 0;  // arrival of a real frame -> the refresh that showed it (DXGI frame statistics);
                                  // 0 while the overlay is hidden (nothing is shown)
    double presentMs = 0;       // average time spent inside Present()
    double acquireMs = 0;       // average wait for a captured frame
    double pushMs = 0;          // average CPU time to hand a captured frame to the GPU (copy + queued passes)
    double captureAgeMs = 0;    // average age of a captured frame when it is ready (capture delivery + loop wait)
    int gpuPriority = 0;        // IDXGIDevice::SetGPUThreadPriority value that was accepted (0 = default)
    int flowLevel = 1;          // current flow scale level (0 = 100 % ... 3 = 12.5 %)
    bool autoFlow = false;      // flow scale adapts to the GPU budget
    bool powerSaver = false;    // power saver rules are active
    bool integratedGpu = false; // the frame generation GPU has little dedicated memory (iGPU)
    std::string captureApi;     // "WGC" / "DXGI" (what is actually used)
    bool hdr = false;           // pipeline runs in scRGB (FP16)
    // Dual GPU (Phase 15): the GPU that drives the game's monitor vs. the frame generation GPU (settings adapter).
    std::string displayGpu;
    bool crossAdapter = false;
    // Phase 19: automatic rebuilds after a GPU reset (TDR / driver update) or a monitor change.
    int recoveries = 0;
    std::string lastRecovery;  // FG runs on another GPU: Windows copies capture and overlay between adapters
    int hags = -1;              // hardware-accelerated GPU scheduling: -1 unknown, 0 off, 1 on
    bool vblankLocked = false;  // pacing aims at the monitor's refreshes
    int displayDrops = 0;       // generated frames skipped because they would share a refresh
    double displayPeriodMs = 0; // refresh period the pacer aims at (vblank lock)
    bool overlayVisible = false;
    bool sceneChange = false;
    bool extrapolating = false;
    bool fastMotion = false;    // interpolating because the image moves fast (extrapolation would smear)
    double motionPx = 0;        // 90th percentile motion per real frame, % of the frame width (only when motionKnown)
    bool motionKnown = false;   // motionPx is measured (only the latency budget reads the motion summary back)
    bool minimized = false;     // the target window is minimized: the session waits for it
    uint64_t staleFrames = 0;   // captured frames replaced by a fresher one (the pool filled up while the loop was stuck)
    int resyncs = 0;            // real frames shown alone after a hitch (no interpolation across the gap)
    bool halfRate = false;      // "Ekrana uyarla" runs at half the refresh while the GPU is full
    double vramMb = 0;          // video memory used by this process (all adapters, local segments)
    int uneven = 0;             // last second: visible present intervals > 1.5x their median (graph: red)
    double worstIntervalMs = 0; // last second: longest visible present interval
    uint64_t unevenTotal = 0, intervalsTotal = 0;  // whole session
    uint64_t realFrames = 0;
    uint64_t generatedFrames = 0;
    uint64_t droppedCaptures = 0;  // capture frames skipped because a newer one was available
    uint64_t sceneCuts = 0;
};

// --- measurement helpers (Phase 1) ------------------------------------------------------------
struct Corpus;  // garlyfg/evaluation.hpp

// Records `frames` consecutive captured frames of a window, oldest first (no frames are skipped on
// purpose; gaps show up in the timestamps). Used by fg_record to build fg_quality --corpus data.
bool recordWindow(uintptr_t hwnd, int frames, Corpus& out, std::string* error, int timeoutMs = 15000);
// The same, but what the monitor really shows over the window (DWM composition: GarlyFG's overlay and its counter
// included). GDI screenshots cannot see the DirectComposition overlay; this is how it is checked visually.
bool recordScreen(uintptr_t hwnd, int frames, Corpus& out, std::string* error, int timeoutMs = 15000);

// The game's own frame rate as Windows.Graphics.Capture delivers it, without frame generation or an overlay
// (baseline for "how much does GarlyFG cost the game"). One value per second in perSecond.
bool measureWindowFps(uintptr_t hwnd, double seconds, std::vector<double>& perSecond, std::string* error,
                      std::vector<double>* worstGapMs = nullptr);  // longest gap between frames, per second

struct LatencyReport {
    int samples = 0;
    int unmatched = 0;  // bright frames seen on screen without a matching flash timestamp
    double meanMs = 0, medianMs = 0, p95Ms = 0, minMs = 0, maxMs = 0;
};
// Watches what is really composed on the monitor (monitor capture, so GarlyFG's overlay is included)
// in the centre of `hwnd` and detects white flashes produced by `fg_testwindow --flash`. Each detection
// is matched with the flash timestamps that fg_testwindow writes to `flashLog`, giving the
// game-present -> on-screen latency of whatever pipeline is active.
bool measureFlashLatency(uintptr_t hwnd, const std::string& flashLog, double seconds, LatencyReport& out,
                         std::string* error);

class LiveSession {
public:
    LiveSession();
    ~LiveSession();
    LiveSession(const LiveSession&) = delete;
    LiveSession& operator=(const LiveSession&) = delete;

    bool start(const LiveConfig& cfg, std::string* error);
    // Stops the session. timeoutMs < 0 waits for ever; otherwise a session stuck in a system call is abandoned
    // after timeoutMs (its thread is detached) and false is returned.
    bool stop(int timeoutMs = 3000);
    bool running() const;
    LiveStats stats() const;
    // Show / hide the overlay counter while running (in-game shortcut).
    void setCounterVisible(bool visible);
    // Change the counter's look / content while running (no restart).
    void setCounterStyle(const CounterStyle& style);
    // After stop() returned false: the call the abandoned session was blocked in (e.g. "overlay.present").
    const char* stuckIn() const { return stuckIn_; }
    // ... and the modules on its call stack at that moment, innermost first (e.g. "win32u > dxgi > garlyfg").
    const std::string& stuckStack() const { return stuckStack_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    void* windowLock_ = nullptr;  // named mutex: one game mode session per window, across processes
    const char* stuckIn_ = "";
    std::string stuckStack_;
};

}  // namespace gfg
