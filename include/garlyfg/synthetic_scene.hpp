#pragma once
// Procedural, analytic-in-time test scenes. Because any time can be rendered,
// the ground truth for every generated frame is known exactly.
// Time unit = one real frame: real frames are at integer times.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "garlyfg/image.hpp"

namespace gfg {

class ThreadPool;
class Game3D;

enum class SceneType {
    Objects,   // textured objects moving over a panning background (occlusions)
    Pan,       // global camera pan
    Rotate,    // rotating disk + moving bar
    Fast,      // large motion (40+ px/frame at 720p)
    SceneCut,  // every real frame is a different scene (tests cut detection)
    VeryFast,  // very large motion (objects 140-200 px/frame at 1280 width, background 48 px/frame)
    HudAlpha,  // panning world under a semi-transparent HUD panel (alpha-blended box and text)
    Fade,      // objects scene fading to black (-12 % brightness per frame), HUD unaffected
    Particles, // 120 small semi-transparent (alpha 0.5) particles at 6-20 px/frame over a panning background
    Accel,     // accelerating camera pan and objects (speed changes every frame: tests extrapolation models)
    Game3D,    // ray-cast 3D courtyard, first-person camera walking, running and flicking the view (src/game3d.hpp)
    Count
};

const char* toString(SceneType s);
bool parseScene(const std::string& s, SceneType& out);

class SyntheticScene {
public:
    SyntheticScene(SceneType type, int width, int height, uint32_t seed = 1);

    // Anti-aliasing: n x n samples per pixel for the world and the objects (HUD stays pixel exact).
    // Games render with AA / TAA; the aliased (n = 1) renderer makes every sub-pixel shift of the hard
    // checker edges an error no interpolator can avoid. Default for new scenes: setDefaultAntiAlias().
    void setAntiAlias(int n) { aa_ = n < 1 ? 1 : (n > 4 ? 4 : n); }
    int antiAlias() const { return aa_; }
    static void setDefaultAntiAlias(int n);
    static int defaultAntiAlias();

    void render(double time, ImageRGBA8& out, ThreadPool* pool = nullptr) const;

    // Game3D: the world runs in seconds; time (in real frames) / frameRate = seconds (default 30 FPS).
    void setFrameRate(double fps) { frameRate_ = fps > 1.0 ? fps : 30.0; }
    // Game3D: a camera pose replaces the scripted path (interactive test window); nullptr restores the script.
    struct CameraPose {
        float x, y, z, yaw, pitch;  // metres; radians (yaw 0 looks along +z)
    };
    void setCamera(const CameraPose* pose);
    CameraPose scriptedCamera(double seconds) const;

    SceneType type() const { return type_; }
    // Static overlays drawn on top of every scene (HUD box top-left, subtitle-like text bottom centre
    // without a background, so the world moves around the glyphs). {x0, y0, x1, y1}, x1/y1 exclusive.
    struct Rect {
        int x0, y0, x1, y1;
    };
    std::vector<Rect> hudRects() const;
    Rect translucentHudRect() const;  // semi-transparent HUD panel of SceneType::HudAlpha
    std::vector<Rect> opaqueHudRects() const;  // HUD box + subtitle drawn in every scene
    int width() const { return width_; }
    int height() const { return height_; }

private:
    struct Object {
        int shape;          // 0 circle, 1 rect
        float x0, y0;       // position at time 0
        float vx, vy;       // px per frame
        float rx, ry;       // radius / half extents
        float angle0, omega;  // rotation (rad, rad/frame)
        uint32_t texSeed;
        float r, g, b;
        float alpha = 1.0f;  // opacity (particles: 0.5)
        float ax = 0.0f, ay = 0.0f;  // acceleration, px per frame^2
    };
    struct Layer {
        uint32_t bgSeed;
        float panX, panY;  // px per frame
        float accX = 0.0f, accY = 0.0f;  // pan acceleration, px per frame^2
        float hue;
        std::vector<Object> objects;
    };

    void buildLayer(Layer& L, uint32_t seed) const;

    int aa_ = 2;
    std::shared_ptr<const Game3D> game_;
    double frameRate_ = 30.0;
    bool hasCamera_ = false;
    CameraPose camera_{};
    SceneType type_;
    int width_, height_;
    float scale_;  // resolution scale relative to 1280 px width
    Layer layers_[2];
};

}  // namespace gfg
