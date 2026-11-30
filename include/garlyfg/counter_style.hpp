#pragma once
// Look and content of the in-game FPS counter (overlay). Shared by game mode, the settings file and the GUI preview.

#include <cstdint>
#include <string>

namespace gfg {

// What the counter shows (bit mask).
enum CounterItem : unsigned {
    kCounterMultiplier = 1u << 0,  // "3x"
    kCounterRealFps = 1u << 1,     // the game's own FPS
    kCounterOutputFps = 1u << 2,   // FPS on screen (with generated frames)
    kCounterLatency = 1u << 3,     // real frame -> presentation, ms
    kCounterRatio = 1u << 4,       // output / real frames, e.g. 3.00x
    kCounterGpuTime = 1u << 5,     // GarlyFG GPU work per real frame, ms
    kCounterGraph = 1u << 6,       // frame time graph
};
inline constexpr unsigned kCounterDefaultItems = kCounterMultiplier | kCounterRealFps | kCounterOutputFps | kCounterGraph;

struct CounterStyle {
    int corner = 0;            // 0 top left, 1 top right, 2 bottom left, 3 bottom right
    float scale = 1.0f;        // size multiplier (0.5 .. 3)
    int margin = 16;           // distance from the window edge, px at 1080p
    std::string font = "Bahnschrift";
    bool bold = true;
    uint32_t color = 0xFFFFFF;   // values, 0xRRGGBB
    uint32_t accent = 0xFF002B;  // multiplier and labels
    int background = 60;         // backdrop opacity, %
    bool shadow = true;          // dark outline behind the text (readable without a backdrop)
    bool list = false;           // one item per line with labels, instead of the compact form
    unsigned items = kCounterDefaultItems;
};

// Values the counter shows; refreshed once per second by game mode.
struct CounterValues {
    int multiplier = 2;        // 0: adaptive ("Ekrana uyarla", no fixed multiplier)
    double realFps = 0, outputFps = 0, latencyMs = 0, ratio = 0, gpuMs = 0;
};

}  // namespace gfg
