#pragma once
// Canonical application settings. Options and CLI are views/adapters of this state.

#include <map>
#include <string>

#include "garlyfg/counter_style.hpp"
#include "garlyfg/garlyfg.hpp"

namespace gfg::app {

struct AppSettings {
    FGSettings engine;
    int latency = 4;             // LatencyMode ordinal (4 = Auto), kept independent of live-only headers
    bool counterVisible = true;
    int captureApi = 0;          // 0 auto, 1 WGC, 2 DXGI
    bool powerSaver = false;     // game mode: lower GPU load (laptops, integrated GPUs)
    int counterCorner = 0;       // overlay counter: 0 top left, 1 top right, 2 bottom left, 3 bottom right
    double counterScale = 1.0;   // overlay counter text size
    bool counterDetail = false;  // overlay counter second line (latency, ratio)
    // Counter look (GUI: Ayarlar > FPS sayacı). counterItems < 0: the default items (+ detail).
    std::string counterFont = "Bahnschrift";
    bool counterBold = true;
    unsigned counterColor = 0xFFFFFF, counterAccent = 0xFF002B;
    int counterBackground = 60;  // %
    bool counterShadow = true;
    bool counterList = false;
    int counterItems = -1;
    int counterMargin = 16;
    double targetFps = 0.0;      // 0 fixed multiplier, -1 display refresh, >0 explicit target
    double adaptiveTarget = -1.0;  // target used by "Ekrana uyarla" (-1 display refresh), kept while a fixed multiplier is chosen
    SceneType scene = SceneType::Objects;
    double demoFps = 30.0;
    int demoWidth = 1280, demoHeight = 720;
    int slowMo = 0;
    bool advanced = false;
    bool autoStart = false;
    // In-game shortcuts (GUI only): "Ctrl+Alt+G" form, "" = off. 0 Frame Gen on/off, 1 multiplier, 2 counter.
    std::string hotkeys[3] = {"Ctrl+Alt+G", "Ctrl+Alt+M", "Ctrl+Alt+H"};
    int sourceVersion = 2;
    std::map<std::string, std::string> unknown;  // forward-compatible keys, preserved verbatim
};

}  // namespace gfg::app
