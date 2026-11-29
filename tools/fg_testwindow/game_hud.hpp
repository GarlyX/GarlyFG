#pragma once
// The test game's HUD, drawn into the UI layer every frame like a game's interface: the parts frame generation
// finds hard. Static screen-space elements over a moving world (health and stamina bars, ammo counter, subtitles
// with a dark outline), elements that move with the camera inside a fixed frame (minimap rotating with the view,
// compass strip scrolling with it), numbers that change every few frames (ammo during bursts, objective distance),
// short events (hit markers, a crosshair that spreads while firing, a red damage vignette drawn by the shader).
// Everything is a function of the world time, so a recording shows the same HUD as the live window.

#include <cstdint>
#include <string>
#include <vector>

#include "game3d.hpp"
#include "ui_canvas.hpp"

enum class HudMode { Full, Minimal, Classic, Off, Count };
const char* hudModeId(HudMode m);    // full, minimal, classic, off
const char* hudModeName(HudMode m);  // Turkish
bool parseHudMode(const std::string& s, HudMode& out);
// Muzzle flash strength (0-1) of the HUD weapon's shots at a world time (the scene's effects light it).
float muzzleFlash(double seconds);

class GameHud {
public:
    explicit GameHud(const gfg::Game3D& world) : world_(world) {}
    struct State {
        double seconds = 0.0;     // world time
        gfg::Game3D::Camera cam;  // current view
        float speed = 0.0f;       // camera speed, m/s (stamina)
        HudMode mode = HudMode::Full;
    };
    // Redraws the HUD; clears what the previous frame drew. Returns the damage vignette strength (0-1) for the shader.
    float draw(UiCanvas& ui, const State& st);
    void forget() { drawn_.clear(); }  // after a canvas resize (it was cleared)

private:
    struct Rect {
        int x, y, w, h;
    };
    void track(int x, int y, int w, int h) { drawn_.push_back({x, y, w, h}); }
    void minimap(UiCanvas& ui, const State& st, float s);
    void compass(UiCanvas& ui, const State& st, float s);
    void subtitles(UiCanvas& ui, const State& st, float s);
    void crosshair(UiCanvas& ui, const State& st, float s, float spread, bool hitMarker);

    const gfg::Game3D& world_;
    std::vector<Rect> drawn_;
    double lastSeconds_ = -1.0;
    float stamina_ = 100.0f, health_ = 100.0f;
    int lastHit_ = -1;
};
