#include "game3d.hpp"

#include <algorithm>
#include <cmath>

namespace gfg {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr int kTile = 32;

inline Vec3 v3(float x, float y, float z) { return Vec3{x, y, z}; }
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Vec3 normalize(Vec3 a) {
    const float l = std::sqrt(dot(a, a));
    return l > 0 ? a * (1.0f / l) : a;
}
inline float fract(float x) { return x - std::floor(x); }
inline float smooth(float t) { return t * t * (3.0f - 2.0f * t); }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }

inline uint32_t hash3(int32_t x, int32_t y, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 0x8da6b343u ^ static_cast<uint32_t>(y) * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}
inline float hashF(int32_t x, int32_t y, uint32_t seed) {
    return static_cast<float>(hash3(x, y, seed) & 0xFFFFFFu) * (1.0f / 16777215.0f);
}
float noise(float x, float y, uint32_t seed) {
    const float fx0 = std::floor(x), fy0 = std::floor(y);
    const int ix = static_cast<int>(fx0), iy = static_cast<int>(fy0);
    const float fx = smooth(x - fx0), fy = smooth(y - fy0);
    const float a = hashF(ix, iy, seed), b = hashF(ix + 1, iy, seed);
    const float c = hashF(ix, iy + 1, seed), d = hashF(ix + 1, iy + 1, seed);
    const float ab = a + (b - a) * fx, cd = c + (d - c) * fx;
    return ab + (cd - ab) * fy;
}

// Scripted first-person camera, 30 s loop. Positions: Catmull-Rom through the keys (continuous walking speed);
// view direction: eased segments between keys, so a short segment is a mouse flick that starts and stops.
struct PosKey {
    float t, x, z;
};
const PosKey kPos[] = {{0, 0, -22},  {4, 0, -16},  {8, -6, -12}, {11, -6, -4}, {13, -2, 0},  {16, 4, 2},
                       {19, 8, 8},   {22, 4, 14},  {25, -4, 10}, {28, -4, -6}};
constexpr float kLoop = 30.0f;  // the last key returns to the first at kLoop
struct LookKey {
    float t, yaw, pitch;  // degrees
};
const LookKey kLook[] = {
    {0, 0, 0},       {2, 5, -3},      {3.5f, 5, -3},    {4.0f, 95, 0},     // flick right 90 degrees in 0.5 s
    {5, 95, 0},      {5.4f, -30, 2},                                         // flick left 125 degrees in 0.4 s
    {7, -30, 0},     {9, 10, -5},     {10, 40, 5},      {11, 40, 5},
    {11.3f, 10, 5},  {11.6f, 40, 5},  {11.9f, 10, 5},   {12.2f, 40, 5},    // quick left / right reversals
    {13, 60, 0},     {16, 120, -8},   {17, 120, 15},    {18, 120, -10},    // slow pan, look up and down
    {19, 200, 0},    {21, 260, 0},    {21.5f, 170, 0},                       // flick back while running
    {24, 180, -5},   {26, 270, 0},    {28, 350, 0},     {30, 360, 0}};

float catmull(float p0, float p1, float p2, float p3, float u) {
    return 0.5f * (2 * p1 + (-p0 + p2) * u + (2 * p0 - 5 * p1 + 4 * p2 - p3) * u * u + (-p0 + 3 * p1 - 3 * p2 + p3) * u * u * u);
}

void scriptPos(float s, float& x, float& z) {
    constexpr int n = static_cast<int>(sizeof(kPos) / sizeof(kPos[0]));
    s = fract(s / kLoop) * kLoop;
    int i = 0;
    while (i + 1 < n && kPos[i + 1].t <= s) ++i;
    auto key = [&](int k) -> const PosKey& { return kPos[(k % n + n) % n]; };
    const float t0 = kPos[i].t, t1 = i + 1 < n ? kPos[i + 1].t : kLoop;
    const float u = (s - t0) / (t1 - t0);
    x = catmull(key(i - 1).x, key(i).x, key(i + 1).x, key(i + 2).x, u);
    z = catmull(key(i - 1).z, key(i).z, key(i + 1).z, key(i + 2).z, u);
}

// Extended route (30-62 s), after the classic loop. Positions interpolate linearly between keys (constant speed,
// like a player holding a key) or eased (stop and go); the view eases between keys like the classic route.
struct PosKey2 {
    float t, x, z;
    bool ease;  // ease from this key to the next
};
const PosKey2 kPos2[] = {{30, 0, -22, false},  {33, 0, -1, false},    {36, 0, -1, true},     {39, 0, 2, true},
                         {42, -4, -0.5f, false}, {48, -4, -0.5f, false}, {54, -4, -0.5f, true}, {55, 1, 3.5f, false},
                         {57, 14, 3.5f, false},  {59.5f, 15, -10, true}, {62, 0, -22, false}};
const LookKey kLook2[] = {
    {30, 0, 0},       {33, 0, -2},      {33.4f, 20, 1},   {36, 20, 1},       // sprint, then aim at the fence
    {37, 0, -4},      {39, -30, 0},     {39.5f, -122, 0}, {41.5f, -122, 0},  // jumps, turn into the crouch walk
    {42, 0, 0},       {48, 360, 0},                                          // slow 360 degree pan
    {54, 0, 0},       {54.4f, 51, -2},  {55, 35, 0},      {57, 35, 0},       // (circle 48-54 is analytic)
    {57.3f, 176, 0},  {59.5f, 176, 0},  {60, 231, 0},     {62, 360, 0}};
constexpr float kCircleX = -4.0f, kCircleZ = 4.0f, kCircleR = 4.5f;  // around the crate at (-4, 4)

void extendedPos(float l, float& x, float& z) {
    if (l >= 48.0f && l < 54.0f) {  // circle strafe around the crate, eased start and stop
        const float phi = 2.0f * kPi * smooth((l - 48.0f) / 6.0f);
        x = kCircleX + kCircleR * std::sin(phi);
        z = kCircleZ - kCircleR * std::cos(phi);
        return;
    }
    constexpr int n = static_cast<int>(sizeof(kPos2) / sizeof(kPos2[0]));
    int i = 0;
    while (i + 2 < n && kPos2[i + 1].t <= l) ++i;
    const PosKey2& a = kPos2[i];
    const PosKey2& b = kPos2[i + 1];
    float u = std::clamp((l - a.t) / (b.t - a.t), 0.0f, 1.0f);
    if (a.ease) u = smooth(u);
    x = mix(a.x, b.x, u);
    z = mix(a.z, b.z, u);
}

}  // namespace

const std::vector<Game3D::Segment>& Game3D::segments(bool extended) {
    static const std::vector<Segment> classic = {
        {0.0f, 3.5f, "walk", "Yürüyüş"},
        {3.5f, 4.0f, "flick90", "Hızlı dönüş: sağa 90° (0.5 sn)"},
        {4.0f, 5.0f, "walk2", "Yürüyüş"},
        {5.0f, 5.4f, "flick125", "Hızlı dönüş: sola 125° (0.4 sn)"},
        {5.4f, 9.0f, "strafe", "Yan adım ve yürüyüş"},
        {9.0f, 11.0f, "pan", "Yavaş tarama"},
        {11.0f, 12.2f, "reversals", "Hızlı sağ-sol dönüşler"},
        {12.2f, 16.0f, "colonnade", "Revak boyunca yürüyüş"},
        {16.0f, 18.0f, "updown", "Yukarı / aşağı bakış"},
        {18.0f, 21.0f, "run", "Koşu ve dönüş"},
        {21.0f, 21.5f, "flickback", "Koşarken geri dönüş (90°)"},
        {21.5f, 30.0f, "tour", "Avlu turu"}};
    static const std::vector<Segment> all = [] {
        std::vector<Segment> v = classic;
        v.insert(v.end(), {{30.0f, 33.0f, "sprint", "Düz koşu (ileri)"},
                           {33.0f, 36.0f, "zoom", "Nişan alma: yakınlaştırma (FOV 62° → 28°)"},
                           {36.0f, 39.0f, "jump", "Zıplama ×2"},
                           {39.0f, 42.0f, "crouch", "Çömelerek yürüyüş"},
                           {42.0f, 48.0f, "pan360", "Yavaş 360° tarama"},
                           {48.0f, 54.0f, "circle", "Sandık çevresinde daire (yan adım)"},
                           {54.0f, 57.0f, "fence", "Çit boyunca koşu"},
                           {57.0f, 62.0f, "return", "Başa dönüş"}});
        return v;
    }();
    return extended ? all : classic;
}

Game3D::Game3D(uint32_t seed) : seed_(seed) {
    sun_ = normalize(v3(-0.45f, 0.75f, 0.35f));
    // Buildings around the courtyard (a gap in the east side shows the distance).
    addBox(v3(-30, 0, 24), v3(30, 14, 32), 1);
    addBox(v3(-30, 0, -38), v3(30, 10, -30), 1);
    addBox(v3(-36, 0, -30), v3(-24, 18, 24), 1);
    addBox(v3(22, 0, -30), v3(30, 12, 6), 1);
    addBox(v3(22, 0, 10), v3(30, 20, 24), 1);
    // Colonnade with a roof beam: thin vertical structures in front of a far background (parallax, disocclusion).
    for (int i = 0; i < 10; ++i) {
        const float z = -18.0f + 4.0f * i;
        addBox(v3(-10.4f, 0, z - 0.4f), v3(-9.6f, 6, z + 0.4f), 2);
    }
    addBox(v3(-11, 6, -19), v3(-9, 6.6f, 19), 2);
    // Crates, some stacked.
    const float crates[][4] = {{3, -10, 1.2f, 0}, {4.4f, -10.3f, 1.0f, 0}, {3.4f, -10.1f, 0.9f, 1.2f},
                               {-4, 4, 1.4f, 0},  {-2.4f, 4.5f, 1.0f, 0},  {9, -3, 1.2f, 0},
                               {9.2f, -3.1f, 0.9f, 1.2f}, {-6, -14, 1.3f, 0}};
    for (const auto& c : crates)
        addBox(v3(c[0] - c[2] / 2, c[3], c[1] - c[2] / 2), v3(c[0] + c[2] / 2, c[3] + c[2], c[1] + c[2] / 2), 3);
    // Fence: thin bars and two rails (the hardest case for motion vectors).
    for (int i = 0; i <= 34; ++i) {
        const float x = 2.0f + 0.35f * i;
        addBox(v3(x - 0.03f, 0, 5.97f), v3(x + 0.03f, 1.6f, 6.03f), 4);
    }
    addBox(v3(2, 0.5f, 5.96f), v3(14, 0.56f, 6.04f), 4);
    addBox(v3(2, 1.4f, 5.96f), v3(14, 1.46f, 6.04f), 4);
    // Trees: trunk + leafy crown.
    const float trees[][2] = {{8, -8}, {14, 14}, {-4, 18}, {16, -20}};
    for (const auto& t : trees) {
        addBox(v3(t[0] - 0.25f, 0, t[1] - 0.25f), v3(t[0] + 0.25f, 3.2f, t[1] + 0.25f), 6);
        addSphere(v3(t[0], 4.6f, t[1]), 2.0f, 7);
    }
    // Characters walking back and forth across the view at different depths.
    const float walks[][5] = {{-8, -6, 6, -6, 7}, {2, -14, 2, 10, 9}, {-6, 12, 10, 2, 8}, {12, -12, -2, -2, 6}};
    for (int w = 0; w < 4; ++w) {
        Walker wk;
        wk.a = v3(walks[w][0], 0, walks[w][1]);
        wk.b = v3(walks[w][2], 0, walks[w][3]);
        wk.period = walks[w][4];
        wk.phase = 0.23f * w;
        walkers_.push_back(wk);
        addBox(v3(-0.25f, 0, -0.18f), v3(0.25f, 1.45f, 0.18f), 5, w);
        addSphere(v3(0, 1.68f, 0), 0.17f, 8, w);
    }
    for (size_t i = 0; i < prims_.size(); ++i) prims_[i].seed = seed_ * 7919u + static_cast<uint32_t>(i) * 104729u;

    // Shadow bins of the static primitives in the plane perpendicular to the sun.
    sunU_ = normalize(cross(sun_, v3(0, 1, 0)));
    sunV_ = cross(sunU_, sun_);
    float u0 = 1e30f, v0 = 1e30f, u1 = -1e30f, v1 = -1e30f;
    std::vector<float> rects;
    for (const Prim& p : prims_) {
        float a0 = 1e30f, b0 = 1e30f, a1 = -1e30f, b1 = -1e30f;
        if (p.walker < 0) {
            const Vec3 lo = p.kind == 0 ? p.lo : p.lo - v3(p.hi.x, p.hi.x, p.hi.x);
            const Vec3 hi = p.kind == 0 ? p.hi : p.lo + v3(p.hi.x, p.hi.x, p.hi.x);
            for (int c = 0; c < 8; ++c) {
                const Vec3 q = v3(c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z);
                const float a = dot(q, sunU_), b = dot(q, sunV_);
                a0 = std::min(a0, a); a1 = std::max(a1, a);
                b0 = std::min(b0, b); b1 = std::max(b1, b);
            }
            u0 = std::min(u0, a0); u1 = std::max(u1, a1);
            v0 = std::min(v0, b0); v1 = std::max(v1, b1);
        }
        rects.insert(rects.end(), {a0, b0, a1, b1});
    }
    shadowU0_ = u0;
    shadowV0_ = v0;
    shadowW_ = static_cast<int>((u1 - u0) / shadowCell_) + 1;
    shadowH_ = static_cast<int>((v1 - v0) / shadowCell_) + 1;
    shadowBins_.assign(static_cast<size_t>(shadowW_) * shadowH_, {});
    for (size_t i = 0; i < prims_.size(); ++i) {
        if (prims_[i].walker >= 0) continue;
        const int x0 = static_cast<int>((rects[i * 4] - u0) / shadowCell_), x1 = static_cast<int>((rects[i * 4 + 2] - u0) / shadowCell_);
        const int y0 = static_cast<int>((rects[i * 4 + 1] - v0) / shadowCell_), y1 = static_cast<int>((rects[i * 4 + 3] - v0) / shadowCell_);
        for (int y = std::max(0, y0); y <= std::min(shadowH_ - 1, y1); ++y)
            for (int x = std::max(0, x0); x <= std::min(shadowW_ - 1, x1); ++x)
                shadowBins_[static_cast<size_t>(y) * shadowW_ + x].push_back(static_cast<uint16_t>(i));
    }
}

void Game3D::addBox(Vec3 lo, Vec3 hi, int material, int walker) {
    Prim p;
    p.kind = 0;
    p.lo = lo;
    p.hi = hi;
    p.material = material;
    p.walker = walker;
    prims_.push_back(p);
}

void Game3D::addSphere(Vec3 c, float radius, int material, int walker) {
    Prim p;
    p.kind = 1;
    p.lo = c;
    p.hi = v3(radius, 0, 0);
    p.material = material;
    p.walker = walker;
    prims_.push_back(p);
}

Vec3 Game3D::walkerOffset(int w, float seconds) const {
    const Walker& k = walkers_[static_cast<size_t>(w)];
    const float s = 0.5f - 0.5f * std::cos(2.0f * kPi * (seconds / k.period + k.phase));
    return k.a + (k.b - k.a) * s;
}

Game3D::Camera Game3D::scriptedCamera(double seconds, bool extended) const {
    if (extended) {
        const float l = static_cast<float>(seconds - std::floor(seconds / 62.0) * 62.0);
        if (l >= 30.0f) {
            Camera c;
            float x, z, xa, za, xb, zb;
            extendedPos(l, x, z);
            extendedPos(std::max(30.0f, l - 0.05f), xa, za);
            extendedPos(std::min(61.99f, l + 0.05f), xb, zb);
            const float speed = std::hypot(xb - xa, zb - za) / 0.1f;
            // Jumps (36.3 s and 37.8 s, 0.75 s, 0.9 m) and crouching (39-42 s, eyes 0.6 m lower).
            float lift = 0.0f;
            for (float j0 : {36.3f, 37.8f})
                if (l >= j0 && l < j0 + 0.75f) {
                    const float u = (l - j0) / 0.75f;
                    lift = 0.9f * 4.0f * u * (1.0f - u);
                }
            const float crouch = l < 39.0f || l >= 42.0f ? 0.0f
                                 : l < 39.4f            ? smooth((l - 39.0f) / 0.4f)
                                 : l > 41.6f            ? smooth((42.0f - l) / 0.4f)
                                                        : 1.0f;
            const float bob = lift > 0.0f ? 0.0f : 0.035f * std::sin(2.0f * kPi * 1.8f * l) * std::clamp(speed / 3.0f, 0.0f, 1.0f);
            c.pos = v3(x, 1.65f - 0.6f * crouch + lift + bob, z);
            float yaw, pitch;
            if (l >= 48.0f && l < 54.0f) {  // circle strafe: always looking at the crate
                yaw = -360.0f * smooth((l - 48.0f) / 6.0f);
                pitch = -6.0f;
            } else {
                constexpr int n = static_cast<int>(sizeof(kLook2) / sizeof(kLook2[0]));
                int i = 0;
                while (i + 2 < n && kLook2[i + 1].t <= l) ++i;
                const LookKey& a = kLook2[i];
                const LookKey& b = kLook2[i + 1];
                const float u = smooth(std::clamp((l - a.t) / (b.t - a.t), 0.0f, 1.0f));
                yaw = mix(a.yaw, b.yaw, u);
                pitch = mix(a.pitch, b.pitch, u);
            }
            // Aiming down sights: field of view 62 -> 28 degrees in 0.25 s, a small sway while aimed, back at 35.5 s.
            const float zoom = l < 33.5f || l >= 35.75f ? 0.0f
                               : l < 33.75f          ? smooth((l - 33.5f) / 0.25f)
                               : l > 35.5f           ? smooth((35.75f - l) / 0.25f)
                                                     : 1.0f;
            c.fovY = mix(62.0f, 28.0f, zoom);
            yaw += zoom * 0.4f * std::sin(2.0f * kPi * 1.3f * l);
            pitch += zoom * 0.25f * std::sin(2.0f * kPi * 0.9f * l);
            c.yaw = yaw * kPi / 180.0f;
            c.pitch = pitch * kPi / 180.0f;
            return c;
        }
        seconds = l;
    }
    const float s = static_cast<float>(seconds);
    Camera c;
    float x, z;
    scriptPos(s, x, z);
    // Head bob while walking, scaled by the walking speed.
    float xa, za, xb, zb;
    scriptPos(s - 0.05f, xa, za);
    scriptPos(s + 0.05f, xb, zb);
    const float speed = std::hypot(xb - xa, zb - za) / 0.1f;
    const float bob = 0.035f * std::sin(2.0f * kPi * 1.8f * s) * std::clamp(speed / 3.0f, 0.0f, 1.0f);
    c.pos = v3(x, 1.65f + bob, z);
    constexpr int n = static_cast<int>(sizeof(kLook) / sizeof(kLook[0]));
    const float l = fract(s / kLoop) * kLoop;
    int i = 0;
    while (i + 1 < n && kLook[i + 1].t <= l) ++i;
    const LookKey& a = kLook[i];
    const LookKey& b = i + 1 < n ? kLook[i + 1] : kLook[i];
    const float u = b.t > a.t ? smooth(std::clamp((l - a.t) / (b.t - a.t), 0.0f, 1.0f)) : 0.0f;
    c.yaw = mix(a.yaw, b.yaw, u) * kPi / 180.0f;
    c.pitch = mix(a.pitch, b.pitch, u) * kPi / 180.0f;
    return c;
}

bool Game3D::primBounds(const Frame& f, int i, Vec3& lo, Vec3& hi) const {
    const Prim& p = prims_[static_cast<size_t>(i)];
    const Vec3 off = p.walker >= 0 ? f.walkerPos[static_cast<size_t>(p.walker)] : Vec3{};
    if (p.kind == 0) {
        lo = p.lo + off;
        hi = p.hi + off;
    } else {
        const Vec3 r = v3(p.hi.x, p.hi.x, p.hi.x);
        lo = p.lo + off - r;
        hi = p.lo + off + r;
    }
    return true;
}

void Game3D::prepare(double seconds, const Camera& cam, int width, int height, Frame& f) const {
    f.seconds = static_cast<float>(seconds);
    f.width = width;
    f.height = height;
    f.pos = cam.pos;
    f.fwd = v3(std::sin(cam.yaw) * std::cos(cam.pitch), std::sin(cam.pitch), std::cos(cam.yaw) * std::cos(cam.pitch));
    f.right = v3(std::cos(cam.yaw), 0, -std::sin(cam.yaw));
    f.up = cross(f.fwd, f.right);
    f.tanY = std::tan(0.5f * cam.fovY * kPi / 180.0f);
    f.tanX = f.tanY * static_cast<float>(width) / static_cast<float>(height);
    f.walkerPos.resize(walkers_.size());
    for (size_t w = 0; w < walkers_.size(); ++w) f.walkerPos[w] = walkerOffset(static_cast<int>(w), f.seconds);
    f.dynamicPrims.clear();
    f.dynamicShadowRect.clear();
    for (size_t i = 0; i < prims_.size(); ++i) {
        if (prims_[i].walker < 0) continue;
        f.dynamicPrims.push_back(static_cast<int>(i));
        Vec3 lo, hi;
        primBounds(f, static_cast<int>(i), lo, hi);
        float a0 = 1e30f, b0 = 1e30f, a1 = -1e30f, b1 = -1e30f;
        for (int c = 0; c < 8; ++c) {
            const Vec3 q = v3(c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z);
            const float a = dot(q, sunU_), b = dot(q, sunV_);
            a0 = std::min(a0, a); a1 = std::max(a1, a);
            b0 = std::min(b0, b); b1 = std::max(b1, b);
        }
        f.dynamicShadowRect.insert(f.dynamicShadowRect.end(), {a0, b0, a1, b1});
    }
    f.tilesX = (width + kTile - 1) / kTile;
    const int tilesY = (height + kTile - 1) / kTile;
    f.tiles.assign(static_cast<size_t>(f.tilesX) * tilesY, {});
    for (int i = 0; i < static_cast<int>(prims_.size()); ++i) {
        Vec3 lo, hi;
        primBounds(f, i, lo, hi);
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        bool behind = false, anyFront = false;
        for (int c = 0; c < 8; ++c) {
            const Vec3 q = v3(c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z) - f.pos;
            const float z = dot(q, f.fwd);
            if (z < 0.05f) {
                behind = true;
                continue;
            }
            anyFront = true;
            const float sx = (dot(q, f.right) / (z * f.tanX) * 0.5f + 0.5f) * width;
            const float sy = (0.5f - dot(q, f.up) / (z * f.tanY) * 0.5f) * height;
            x0 = std::min(x0, sx); x1 = std::max(x1, sx);
            y0 = std::min(y0, sy); y1 = std::max(y1, sy);
        }
        if (!anyFront) continue;  // entirely behind the camera
        if (behind) {             // crosses the camera plane: may cover anything
            x0 = 0; y0 = 0; x1 = static_cast<float>(width); y1 = static_cast<float>(height);
        }
        const int tx0 = std::max(0, static_cast<int>(std::floor(x0 - 1)) / kTile);
        const int tx1 = std::min(f.tilesX - 1, static_cast<int>(std::floor(x1 + 1)) / kTile);
        const int ty0 = std::max(0, static_cast<int>(std::floor(y0 - 1)) / kTile);
        const int ty1 = std::min(tilesY - 1, static_cast<int>(std::floor(y1 + 1)) / kTile);
        if (x1 < 0 || y1 < 0 || x0 > width || y0 > height) continue;
        for (int ty = ty0; ty <= ty1; ++ty)
            for (int tx = tx0; tx <= tx1; ++tx) f.tiles[static_cast<size_t>(ty) * f.tilesX + tx].push_back(static_cast<uint16_t>(i));
    }
}

bool Game3D::intersect(const Frame& f, int i, const Vec3& o, const Vec3& d, const Vec3& inv, float tMax, float& t,
                       Vec3& n) const {
    const Prim& p = prims_[static_cast<size_t>(i)];
    const Vec3 off = p.walker >= 0 ? f.walkerPos[static_cast<size_t>(p.walker)] : Vec3{};
    if (p.kind == 0) {
        const Vec3 lo = p.lo + off, hi = p.hi + off;
        const float tx1 = (lo.x - o.x) * inv.x, tx2 = (hi.x - o.x) * inv.x;
        const float ty1 = (lo.y - o.y) * inv.y, ty2 = (hi.y - o.y) * inv.y;
        const float tz1 = (lo.z - o.z) * inv.z, tz2 = (hi.z - o.z) * inv.z;
        const float ax = std::min(tx1, tx2), ay = std::min(ty1, ty2), az = std::min(tz1, tz2);
        const float tmin = std::max(ax, std::max(ay, az));
        const float tmax = std::min(std::max(tx1, tx2), std::min(std::max(ty1, ty2), std::max(tz1, tz2)));
        if (tmax < tmin || tmin < 1e-4f || tmin >= tMax) return false;
        t = tmin;
        if (tmin == ax) n = v3(d.x > 0 ? -1.0f : 1.0f, 0, 0);
        else if (tmin == ay) n = v3(0, d.y > 0 ? -1.0f : 1.0f, 0);
        else n = v3(0, 0, d.z > 0 ? -1.0f : 1.0f);
        return true;
    }
    const Vec3 c = p.lo + off;
    const float r = p.hi.x;
    const Vec3 oc = o - c;
    const float b = dot(oc, d);
    const float h = b * b - (dot(oc, oc) - r * r);
    if (h < 0) return false;
    const float tt = -b - std::sqrt(h);
    if (tt < 1e-4f || tt >= tMax) return false;
    t = tt;
    n = (o + d * tt - c) * (1.0f / r);
    return true;
}

bool Game3D::shadowed(const Frame& f, const Vec3& p) const {
    const Vec3 d = sun_;
    const Vec3 inv = v3(1.0f / (std::fabs(d.x) > 1e-6f ? d.x : 1e-6f), 1.0f / d.y, 1.0f / (std::fabs(d.z) > 1e-6f ? d.z : 1e-6f));
    float t;
    Vec3 n;
    const float pu = dot(p, sunU_), pv = dot(p, sunV_);
    for (size_t k = 0; k < f.dynamicPrims.size(); ++k) {
        const float* r = &f.dynamicShadowRect[k * 4];
        if (pu < r[0] || pu > r[2] || pv < r[1] || pv > r[3]) continue;
        if (intersect(f, f.dynamicPrims[k], p, d, inv, 1e30f, t, n)) return true;
    }
    const int cx = static_cast<int>((pu - shadowU0_) / shadowCell_);
    const int cy = static_cast<int>((pv - shadowV0_) / shadowCell_);
    if (cx < 0 || cy < 0 || cx >= shadowW_ || cy >= shadowH_) return false;
    for (uint16_t i : shadowBins_[static_cast<size_t>(cy) * shadowW_ + cx])
        if (intersect(f, i, p, d, inv, 1e30f, t, n)) return true;
    return false;
}

void Game3D::sky(const Frame& f, const Vec3& d, float& r, float& g, float& b) const {
    const float up = std::sqrt(std::max(d.y, 0.0f));
    r = mix(0.62f, 0.16f, up);
    g = mix(0.70f, 0.34f, up);
    b = mix(0.80f, 0.72f, up);
    if (d.y > 0.02f) {
        // Clouds drifting with the wind.
        const float u = d.x / d.y * 0.6f + 0.02f * f.seconds, v = d.z / d.y * 0.6f;
        const float c = 0.65f * noise(u, v, seed_ + 11) + 0.35f * noise(u * 3.1f, v * 3.1f, seed_ + 12);
        const float cover = smooth(std::clamp((c - 0.55f) / 0.25f, 0.0f, 1.0f)) * std::min(1.0f, d.y * 4.0f);
        r = mix(r, 0.95f, cover);
        g = mix(g, 0.95f, cover);
        b = mix(b, 0.97f, cover);
    }
    const float s = std::max(0.0f, dot(d, sun_));
    const float s2 = s * s, s4 = s2 * s2, s8 = s4 * s4;
    const float glow = (s > 0.97f ? std::exp(300.0f * std::log(s)) * 2.0f : 0.0f) + s8 * s4 * 0.15f;
    r += glow;
    g += glow * 0.92f;
    b += glow * 0.75f;
}

void Game3D::material(const Frame& f, int prim, const Vec3& pw, const Vec3& n, float& r, float& g, float& b) const {
    if (prim < 0) {  // ground: stone tiles with mortar, patches of grass
        const float tx = pw.x * 0.5f, tz = pw.z * 0.5f;
        const int ix = static_cast<int>(std::floor(tx)), iz = static_cast<int>(std::floor(tz));
        const float mx = std::min(fract(tx), 1 - fract(tx)), mz = std::min(fract(tz), 1 - fract(tz));
        const float tileVar = hashF(ix, iz, seed_ + 1);
        const float detail = noise(pw.x * 3.0f, pw.z * 3.0f, seed_ + 2);
        float k = (0.24f + 0.14f * tileVar) * (0.75f + 0.5f * detail);
        if (std::min(mx, mz) < 0.03f) k *= 0.45f;
        r = k * 1.02f; g = k * 0.98f; b = k * 0.9f;
        const float grass = smooth(std::clamp((noise(pw.x * 0.09f, pw.z * 0.09f, seed_ + 3) - 0.55f) / 0.15f, 0.0f, 1.0f));
        if (grass > 0) {
            const float blades = noise(pw.x * 14.0f, pw.z * 14.0f, seed_ + 4);
            r = mix(r, 0.18f + 0.10f * blades, grass);
            g = mix(g, 0.36f + 0.22f * blades, grass);
            b = mix(b, 0.10f + 0.05f * blades, grass);
        }
        return;
    }
    const Prim& p = prims_[static_cast<size_t>(prim)];
    const Vec3 q = p.walker >= 0 ? pw - f.walkerPos[static_cast<size_t>(p.walker)] : pw;  // texture moves with characters
    float u, v;
    if (std::fabs(n.x) > 0.5f) { u = q.z; v = q.y; }
    else if (std::fabs(n.y) > 0.5f) { u = q.x; v = q.z; }
    else { u = q.x; v = q.y; }
    switch (p.material) {
        case 1: {  // brick with a grid of windows
            const float wu = fract(u / 3.0f), wv = fract(v / 3.5f);
            if (std::fabs(n.y) < 0.5f && v > 1.5f && wu > 0.3f && wu < 0.7f && wv > 0.3f && wv < 0.78f) {
                const bool frame = wu < 0.33f || wu > 0.67f || wv < 0.34f || wv > 0.74f || std::fabs(wu - 0.5f) < 0.012f;
                if (frame) { r = 0.75f; g = 0.72f; b = 0.66f; }
                else { r = 0.07f; g = 0.09f; b = 0.13f; }
                return;
            }
            const float row = std::floor(v / 0.22f);
            const float bu = u / 0.5f + (static_cast<int>(row) & 1 ? 0.5f : 0.0f);
            const float mortarU = std::min(fract(bu), 1 - fract(bu)) * 0.5f, mortarV = std::min(fract(v / 0.22f), 1 - fract(v / 0.22f)) * 0.22f;
            const float bv = hashF(static_cast<int>(std::floor(bu)), static_cast<int>(row), p.seed);
            if (std::min(mortarU, mortarV) < 0.012f) { r = 0.62f; g = 0.60f; b = 0.56f; return; }
            r = 0.52f + 0.18f * bv; g = 0.26f + 0.08f * bv; b = 0.18f + 0.05f * bv;
            return;
        }
        case 2: {  // concrete
            const float k = 0.5f + 0.15f * noise(u * 2.0f, v * 2.0f, p.seed) + 0.08f * noise(u * 0.7f, v * 6.0f, p.seed + 1);
            r = k; g = k; b = k * 1.03f;
            return;
        }
        case 3: {  // wooden crate: planks and a darker frame
            const float pu = fract(u), pv = fract(v);
            const bool frame = pu < 0.08f || pu > 0.92f || pv < 0.08f || pv > 0.92f;
            const float plank = hashF(static_cast<int>(std::floor(v / 0.2f)), static_cast<int>(std::floor(u)), p.seed);
            const float grain = noise(u * 1.5f, v * 18.0f, p.seed + 2);
            float k = (0.55f + 0.2f * plank) * (0.85f + 0.3f * grain);
            if (frame) k *= 0.6f;
            r = k * 0.78f; g = k * 0.55f; b = k * 0.32f;
            return;
        }
        case 4: r = 0.16f; g = 0.16f; b = 0.18f; return;  // painted metal
        case 5: {  // clothes: coloured, with stripes
            const float hue = hashF(prim, 3, p.seed);
            const float stripe = fract(q.y / 0.15f) < 0.5f ? 1.0f : 0.7f;
            r = (0.25f + 0.5f * hue) * stripe;
            g = (0.2f + 0.3f * (1 - hue)) * stripe;
            b = (0.55f - 0.3f * hue) * stripe;
            return;
        }
        case 6: {  // bark
            const float k = 0.3f + 0.15f * noise(u * 3.0f, v * 0.5f, p.seed) + 0.1f * noise(u * 20.0f, v * 2.0f, p.seed + 1);
            r = k * 0.9f; g = k * 0.65f; b = k * 0.4f;
            return;
        }
        case 7: {  // leaves: high-frequency detail on the crown
            const float a = std::atan2(n.z, n.x), e = n.y;
            const float l1 = noise(a * 9.0f, e * 9.0f, p.seed), l2 = noise(a * 31.0f, e * 31.0f, p.seed + 1);
            const float k = 0.55f + 0.45f * (0.5f * l1 + 0.5f * l2);
            r = 0.14f * k; g = 0.38f * k; b = 0.10f * k;
            return;
        }
        default: r = 0.82f; g = 0.62f; b = 0.50f; return;  // skin
    }
}

void Game3D::shade(const Frame& f, float px, float py, float& r, float& g, float& b) const {
    const float nx = (px + 0.5f) / f.width * 2.0f - 1.0f;
    const float ny = 1.0f - (py + 0.5f) / f.height * 2.0f;
    const Vec3 d = normalize(f.fwd + f.right * (nx * f.tanX) + f.up * (ny * f.tanY));
    const Vec3 inv = v3(1.0f / (std::fabs(d.x) > 1e-7f ? d.x : 1e-7f), 1.0f / (std::fabs(d.y) > 1e-7f ? d.y : 1e-7f),
                        1.0f / (std::fabs(d.z) > 1e-7f ? d.z : 1e-7f));
    float best = 1e30f;
    int hitPrim = -2;
    Vec3 hitN;
    if (d.y < -1e-5f) {
        best = -f.pos.y / d.y;
        hitPrim = -1;
        hitN = v3(0, 1, 0);
    }
    const int tx = std::clamp(static_cast<int>(px + 0.5f) / kTile, 0, f.tilesX - 1);
    const int ty = std::clamp(static_cast<int>(py + 0.5f) / kTile, 0, static_cast<int>(f.tiles.size()) / f.tilesX - 1);
    for (uint16_t i : f.tiles[static_cast<size_t>(ty) * f.tilesX + tx]) {
        float t;
        Vec3 n;
        if (intersect(f, i, f.pos, d, inv, best, t, n)) {
            best = t;
            hitPrim = i;
            hitN = n;
        }
    }
    float sr, sg, sb;
    if (hitPrim == -2) {
        sky(f, d, sr, sg, sb);
    } else {
        const Vec3 p = f.pos + d * best;
        float ar, ag, ab;
        material(f, hitPrim, p, hitN, ar, ag, ab);
        const float ndl = std::max(0.0f, dot(hitN, sun_));
        const float lit = ndl > 0.0f && !shadowed(f, p + hitN * 0.01f) ? ndl : 0.0f;
        const float amb = 0.20f + 0.10f * hitN.y;
        sr = ar * (amb * 0.85f + 1.15f * lit * 1.0f);
        sg = ag * (amb * 0.92f + 1.15f * lit * 0.95f);
        sb = ab * (amb * 1.10f + 1.15f * lit * 0.85f);
        // Distance fog towards the horizon colour.
        const float fog = 1.0f - std::exp(-best / 240.0f);
        sr = mix(sr, 0.62f, fog);
        sg = mix(sg, 0.70f, fog);
        sb = mix(sb, 0.80f, fog);
    }
    // Filmic-like tone curve, then display gamma (~1/2.2), through a table.
    static const std::vector<float> lut = [] {
        std::vector<float> t(4097);
        for (int i = 0; i <= 4096; ++i) {
            float c = 4.0f * i / 4096.0f * 1.1f;
            c = c / (1.0f + 0.35f * c);
            t[static_cast<size_t>(i)] = std::pow(std::min(c, 1.0f), 0.4545f);
        }
        return t;
    }();
    auto tone = [&](float c) {
        const float x = std::clamp(c, 0.0f, 4.0f) * 1024.0f;
        const int i = std::min(static_cast<int>(x), 4095);
        return lut[static_cast<size_t>(i)] + (lut[static_cast<size_t>(i) + 1] - lut[static_cast<size_t>(i)]) * (x - i);
    };
    r = tone(sr);
    g = tone(sg);
    b = tone(sb);
}

}  // namespace gfg
