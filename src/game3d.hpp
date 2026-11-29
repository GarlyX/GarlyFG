#pragma once
// Game-like 3D test scene (SceneType::Game3D): a ray-cast courtyard with buildings, a colonnade, crates, a fence,
// trees and walking characters, lit by a sun with shadows and distance fog. A scripted first-person camera walks,
// runs, strafes, flicks the view like a mouse and reverses direction quickly, so live tests see what a game shows:
// parallax, disocclusion, thin structures, shadows and fast camera turns. Everything is analytic in time, so the
// frame at any instant (between or after real frames) is the exact ground truth.

#include <cstdint>
#include <vector>

namespace gfg {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

class Game3D {
public:
    explicit Game3D(uint32_t seed);

    // Camera state at a moment (seconds); `overrideCamera` replaces the scripted path (interactive test window).
    struct Camera {
        Vec3 pos;
        float yaw = 0, pitch = 0;  // radians; yaw 0 looks along +z, positive yaw turns right
        float fovY = 62.0f;        // vertical field of view, degrees (~95 horizontal at 16:9)
    };
    // extended = false: the classic 30 s route (the CPU reference, quality gates); true: 62 s, the classic route
    // followed by a sprint, aiming down sights (field of view zoom), jumps, crouching, a slow 360 degree pan, a
    // circle strafe, a run along the fence and the way back (the test game).
    Camera scriptedCamera(double seconds, bool extended = false) const;

    // Named parts of the route (test game: info panel, --segment, [ / ] keys). Times in route seconds.
    struct Segment {
        float t0, t1;
        const char* id;    // ASCII, for the command line
        const char* name;  // Turkish, UTF-8
    };
    static const std::vector<Segment>& segments(bool extended);
    static float routeLength(bool extended) { return extended ? 62.0f : 30.0f; }

    // Everything that depends on the instant and the image size, computed once per rendered image.
    struct Frame {
        Vec3 pos, fwd, right, up;
        float tanX = 0, tanY = 0;
        int width = 0, height = 0, tilesX = 0;
        float seconds = 0;
        std::vector<int> dynamicPrims;              // characters at this instant (indices into prims)
        std::vector<Vec3> walkerPos;                // walker offsets at this instant
        std::vector<float> dynamicShadowRect;       // per dynamic primitive: u0, v0, u1, v1 in the sun plane
        std::vector<std::vector<uint16_t>> tiles;   // per 32x32 screen tile: primitives that may cover it
    };
    // Shared by all render threads: prepare() before rendering, then shade() per sample (thread safe).
    void prepare(double seconds, const Camera& cam, int width, int height, Frame& f) const;
    void shade(const Frame& f, float px, float py, float& r, float& g, float& b) const;

    // Scene data for the GPU renderer (d3d11/game3d_gpu.cpp), which ports shade() to HLSL.
    struct Prim {
        int kind = 0;  // 0 box (axis aligned), 1 sphere
        Vec3 lo, hi;   // box bounds; sphere: lo = centre, hi.x = radius
        int material = 0;
        uint32_t seed = 0;
        int walker = -1;  // >= 0: moved by walkers_[walker] (lo / hi are relative to the walker's feet)
    };
    const std::vector<Prim>& prims() const { return prims_; }
    int walkerCount() const { return static_cast<int>(walkers_.size()); }
    Vec3 walkerOffset(int w, float seconds) const;
    Vec3 sun() const { return sun_; }
    uint32_t seed() const { return seed_; }

private:
    struct Walker {
        Vec3 a, b;  // walks between a and b
        float period = 6.0f, phase = 0.0f;
    };
    struct Hit {
        float t = 1e30f;
        int prim = -1;  // -1 ground, -2 nothing
        Vec3 n;
    };

    void addBox(Vec3 lo, Vec3 hi, int material, int walker = -1);
    void addSphere(Vec3 c, float radius, int material, int walker = -1);
    bool primBounds(const Frame& f, int i, Vec3& lo, Vec3& hi) const;  // world bounds at the frame's instant
    bool intersect(const Frame& f, int i, const Vec3& o, const Vec3& d, const Vec3& inv, float tMax, float& t,
                   Vec3& n) const;
    bool shadowed(const Frame& f, const Vec3& p) const;
    void material(const Frame& f, int prim, const Vec3& p, const Vec3& n, float& r, float& g, float& b) const;
    void sky(const Frame& f, const Vec3& d, float& r, float& g, float& b) const;

    uint32_t seed_;
    std::vector<Prim> prims_;
    std::vector<Walker> walkers_;
    Vec3 sun_;
    // Shadow lookup: static primitives binned on a grid in the plane perpendicular to the sun.
    float shadowCell_ = 1.5f, shadowU0_ = 0, shadowV0_ = 0;
    int shadowW_ = 0, shadowH_ = 0;
    std::vector<std::vector<uint16_t>> shadowBins_;
    Vec3 sunU_, sunV_;
};

}  // namespace gfg
