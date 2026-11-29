#include "garlyfg/synthetic_scene.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "garlyfg/thread_pool.hpp"
#include "game3d.hpp"

namespace gfg {

namespace {

constexpr float kPi = 3.14159265358979f;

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
inline float smooth(float t) { return t * t * (3.0f - 2.0f * t); }

float valueNoise(float x, float y, uint32_t seed) {
    const float fx0 = std::floor(x), fy0 = std::floor(y);
    const int ix = static_cast<int>(fx0), iy = static_cast<int>(fy0);
    const float fx = smooth(x - fx0), fy = smooth(y - fy0);
    const float a = hashF(ix, iy, seed), b = hashF(ix + 1, iy, seed);
    const float c = hashF(ix, iy + 1, seed), d = hashF(ix + 1, iy + 1, seed);
    const float ab = a + (b - a) * fx, cd = c + (d - c) * fx;
    return ab + (cd - ab) * fy;
}

void hsv2rgb(float h, float s, float v, float& r, float& g, float& b) {
    h = h - std::floor(h);
    const float hh = h * 6.0f;
    const int i = static_cast<int>(hh) % 6;
    const float f = hh - std::floor(hh);
    const float p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed * 2654435761u + 0x9E3779B9u) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float uni(float a, float b) { return a + (b - a) * (static_cast<float>(next() & 0xFFFFFF) / 16777215.0f); }
};

struct ObjState {
    float cx, cy, cosA, sinA;
};

inline uint8_t toByte(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

}  // namespace

const char* toString(SceneType s) {
    switch (s) {
        case SceneType::Objects: return "objects";
        case SceneType::Pan: return "pan";
        case SceneType::Rotate: return "rotate";
        case SceneType::Fast: return "fast";
        case SceneType::SceneCut: return "scenecut";
        case SceneType::VeryFast: return "veryfast";
        case SceneType::HudAlpha: return "hudalpha";
        case SceneType::Fade: return "fade";
        case SceneType::Particles: return "particles";
        case SceneType::Accel: return "accel";
        case SceneType::Game3D: return "game3d";
        default: return "?";
    }
}

bool parseScene(const std::string& s, SceneType& out) {
    std::string v = s;
    for (auto& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (int i = 0; i < static_cast<int>(SceneType::Count); ++i) {
        if (v == toString(static_cast<SceneType>(i))) {
            out = static_cast<SceneType>(i);
            return true;
        }
    }
    return false;
}

namespace {
int g_defaultAA = 2;
}

void SyntheticScene::setDefaultAntiAlias(int n) { g_defaultAA = n < 1 ? 1 : (n > 4 ? 4 : n); }
int SyntheticScene::defaultAntiAlias() { return g_defaultAA; }

SyntheticScene::SyntheticScene(SceneType type, int width, int height, uint32_t seed)
    : aa_(g_defaultAA), type_(type), width_(width), height_(height), scale_(static_cast<float>(width) / 1280.0f) {
    buildLayer(layers_[0], seed);
    buildLayer(layers_[1], seed * 7919u + 104729u);
    if (type == SceneType::Game3D) game_ = std::make_shared<Game3D>(seed);
}

void SyntheticScene::setCamera(const CameraPose* pose) {
    hasCamera_ = pose != nullptr;
    if (pose) camera_ = *pose;
}

SyntheticScene::CameraPose SyntheticScene::scriptedCamera(double seconds) const {
    if (!game_) return {};
    const Game3D::Camera c = game_->scriptedCamera(seconds);
    return {c.pos.x, c.pos.y, c.pos.z, c.yaw, c.pitch};
}

void SyntheticScene::buildLayer(Layer& L, uint32_t seed) const {
    Rng rng(seed);
    const float s = scale_;
    L.bgSeed = rng.next();
    L.hue = rng.uni(0.0f, 1.0f);
    L.objects.clear();

    auto addObj = [&](int shape, float speedMin, float speedMax, float sizeMin, float sizeMax, float omegaMax) {
        Object o{};
        o.shape = shape;
        o.x0 = rng.uni(0.0f, static_cast<float>(width_));
        o.y0 = rng.uni(0.0f, static_cast<float>(height_));
        const float ang = rng.uni(0.0f, 2.0f * kPi);
        const float sp = rng.uni(speedMin, speedMax) * s;
        o.vx = std::cos(ang) * sp;
        o.vy = std::sin(ang) * sp * 0.6f;
        o.rx = rng.uni(sizeMin, sizeMax) * s;
        o.ry = shape == 0 ? o.rx : o.rx * rng.uni(0.4f, 1.0f);
        o.angle0 = rng.uni(0.0f, 2.0f * kPi);
        o.omega = rng.uni(-omegaMax, omegaMax);
        o.texSeed = rng.next();
        hsv2rgb(rng.uni(0.0f, 1.0f), rng.uni(0.5f, 0.9f), rng.uni(0.7f, 1.0f), o.r, o.g, o.b);
        o.alpha = 1.0f;
        L.objects.push_back(o);
    };

    switch (type_) {
        case SceneType::Objects:
            L.panX = 1.5f * s; L.panY = 0.5f * s;
            for (int i = 0; i < 6; ++i) addObj(i & 1, 3.0f, 10.0f, 30.0f, 90.0f, 0.02f);
            break;
        case SceneType::Pan:
            L.panX = 6.0f * s; L.panY = 2.5f * s;
            break;
        case SceneType::Rotate: {
            L.panX = 0.0f; L.panY = 0.0f;
            Object disk{};
            disk.shape = 0;
            disk.x0 = width_ * 0.5f; disk.y0 = height_ * 0.5f;
            disk.rx = disk.ry = height_ * 0.3f;
            disk.omega = 0.05f;
            disk.texSeed = rng.next();
            hsv2rgb(L.hue + 0.5f, 0.7f, 0.95f, disk.r, disk.g, disk.b);
            L.objects.push_back(disk);
            Object bar{};
            bar.shape = 1;
            bar.x0 = 0.0f; bar.y0 = height_ * 0.8f;
            bar.vx = 5.0f * s;
            bar.rx = 120.0f * s; bar.ry = 18.0f * s;
            bar.omega = 0.03f;
            bar.texSeed = rng.next();
            hsv2rgb(L.hue + 0.25f, 0.8f, 0.9f, bar.r, bar.g, bar.b);
            L.objects.push_back(bar);
            break;
        }
        case SceneType::Fast:
            L.panX = 24.0f * s; L.panY = 0.0f;
            for (int i = 0; i < 4; ++i) addObj(i & 1, 30.0f, 45.0f, 40.0f, 80.0f, 0.0f);
            break;
        case SceneType::Accel:
            // Camera pan speeding up (2 -> 7 px/frame over 6 frames) and objects that speed up / slow down.
            L.panX = 2.0f * s; L.panY = 0.5f * s;
            L.accX = 0.8f * s; L.accY = 0.2f * s;
            for (int i = 0; i < 6; ++i) {
                addObj(i & 1, 3.0f, 8.0f, 30.0f, 80.0f, 0.0f);
                const float ang = rng.uni(0.0f, 2.0f * kPi);
                L.objects.back().ax = std::cos(ang) * 1.2f * s;
                L.objects.back().ay = std::sin(ang) * 0.8f * s;
            }
            break;
        case SceneType::Particles:
            // Particle effects / transparent objects: many small blended sprites over each other and the world.
            L.panX = 3.0f * s; L.panY = 1.0f * s;
            for (int i = 0; i < 120; ++i) {
                addObj(0, 6.0f, 20.0f, 3.0f, 8.0f, 0.0f);
                L.objects.back().alpha = 0.5f;
            }
            break;
        case SceneType::Fade:
            L.panX = 1.5f * s; L.panY = 0.5f * s;
            for (int i = 0; i < 6; ++i) addObj(i & 1, 3.0f, 10.0f, 30.0f, 90.0f, 0.02f);
            break;
        case SceneType::HudAlpha:
            L.panX = 6.0f * s; L.panY = 2.5f * s;
            for (int i = 0; i < 2; ++i) addObj(i & 1, 3.0f, 8.0f, 40.0f, 80.0f, 0.0f);
            break;
        case SceneType::VeryFast:
            L.panX = 48.0f * s; L.panY = 0.0f;
            for (int i = 0; i < 4; ++i) addObj(i & 1, 140.0f, 200.0f, 40.0f, 80.0f, 0.0f);
            break;
        case SceneType::SceneCut:
        default:
            L.panX = 2.0f * s; L.panY = 1.0f * s;
            for (int i = 0; i < 4; ++i) addObj(i & 1, 2.0f, 6.0f, 40.0f, 100.0f, 0.0f);
            break;
    }
}

SyntheticScene::Rect SyntheticScene::translucentHudRect() const {
    const float s = scale_;
    const int w = static_cast<int>(240 * s), h = static_cast<int>(120 * s);
    const int x0 = width_ - w - static_cast<int>(16 * s), y0 = static_cast<int>(16 * s);
    return {x0, y0, x0 + w, y0 + h};
}

std::vector<SyntheticScene::Rect> SyntheticScene::hudRects() const {
    if (type_ == SceneType::HudAlpha) return {translucentHudRect()};  // the HUD metric measures the translucent panel
    return opaqueHudRects();
}

std::vector<SyntheticScene::Rect> SyntheticScene::opaqueHudRects() const {
    const float s = scale_;
    const int hudX0 = static_cast<int>(16 * s), hudY0 = static_cast<int>(16 * s);
    const int subW = static_cast<int>(360 * s), subH = static_cast<int>(24 * s);
    const int subX0 = (width_ - subW) / 2, subY0 = height_ - static_cast<int>(64 * s);
    std::vector<Rect> r{{hudX0, hudY0, hudX0 + static_cast<int>(220 * s), hudY0 + static_cast<int>(40 * s)},
                        {subX0, subY0, subX0 + subW, subY0 + subH}};
    if (type_ == SceneType::Game3D) {  // crosshair in the centre
        const int c = static_cast<int>(12 * s) + 2;
        r.push_back({width_ / 2 - c, height_ / 2 - c, width_ / 2 + c + 1, height_ / 2 + c + 1});
    }
    return r;
}

void SyntheticScene::render(double time, ImageRGBA8& out, ThreadPool* pool) const {
    if (out.width != width_ || out.height != height_) out.resize(width_, height_);

    const Layer& L = (type_ == SceneType::SceneCut)
                         ? layers_[static_cast<int64_t>(std::floor(time + 0.5)) & 1]
                         : layers_[0];
    const float s = scale_;
    const float ft = static_cast<float>(time);

    std::vector<ObjState> states(L.objects.size());
    for (size_t i = 0; i < L.objects.size(); ++i) {
        const Object& o = L.objects[i];
        const float margin = std::hypot(o.rx, o.ry) + 4.0f;
        const float pw = width_ + 2.0f * margin, ph = height_ + 2.0f * margin;
        float cx = std::fmod(o.x0 + o.vx * ft + 0.5f * o.ax * ft * ft + margin, pw);
        if (cx < 0) cx += pw;
        float cy = std::fmod(o.y0 + o.vy * ft + 0.5f * o.ay * ft * ft + margin, ph);
        if (cy < 0) cy += ph;
        const float a = o.angle0 + o.omega * ft;
        states[i] = {cx - margin, cy - margin, std::cos(a), std::sin(a)};
    }

    const float panU = L.panX * ft + 0.5f * L.accX * ft * ft, panV = L.panY * ft + 0.5f * L.accY * ft * ft;
    const float inv40 = 1.0f / (40.0f * s), inv10 = 1.0f / (10.0f * s), inv4 = 1.0f / (4.0f * s);
    const float grid = 64.0f * s;
    float baseR, baseG, baseB;
    hsv2rgb(L.hue, 0.55f, 1.0f, baseR, baseG, baseB);

    // Static HUD rectangle (tests that overlays stay sharp).
    const int hudX0 = static_cast<int>(16 * s), hudY0 = static_cast<int>(16 * s);
    const int hudX1 = hudX0 + static_cast<int>(220 * s), hudY1 = hudY0 + static_cast<int>(40 * s);
    const float cellW = 8.0f * s, cellH = 12.0f * s;
    // Subtitle-like text (Phase 7): white glyph strokes with a dark 1 px edge, no background box.
    const std::vector<Rect> huds = opaqueHudRects();
    const Rect sub = huds[1];
    const float subCellW = 12.0f * s, subCellH = static_cast<float>(sub.y1 - sub.y0);
    // Semi-transparent HUD panel (HudAlpha only): darkened box (alpha 0.45) with text at alpha 0.6.
    const bool translucent = type_ == SceneType::HudAlpha;
    // Fade scene: the world (not the HUD) darkens linearly, 12 % of the full brightness per frame.
    const float fade = type_ == SceneType::Fade ? std::max(0.05f, 1.0f - 0.12f * ft) : 1.0f;
    const Rect tp = translucentHudRect();
    const float tpCellW = 10.0f * s, tpCellH = 16.0f * s;

    // Game3D: camera and screen tiles once per image, then one ray per sample.
    Game3D::Frame gameFrame;
    if (game_) {
        // Time 0 is 3.7 s into the camera script, during the fast 90 degree flick: the first frames of the walk are
        // nearly static, where a plain blend is already exact and the quality gates would measure nothing.
        const double seconds = 3.7 + time / frameRate_;
        Game3D::Camera cam = game_->scriptedCamera(seconds);
        if (hasCamera_) {
            cam.pos = Vec3{camera_.x, camera_.y, camera_.z};
            cam.yaw = camera_.yaw;
            cam.pitch = camera_.pitch;
        }
        game_->prepare(seconds, cam, width_, height_, gameFrame);
    }
    const Game3D* game = game_.get();
    const int crossC = static_cast<int>(12 * s), crossT = std::max(1, static_cast<int>(1.5f * s + 0.5f));

    // World + objects at a sub-pixel position.
    auto shade = [&](float px, float py, float& r, float& g, float& b) {
                if (game) {
                    game->shade(gameFrame, px, py, r, g, b);
                    return;
                }
                // --- background (world space) ---
                const float u = px + panU, v = py + panV;
                const float n1 = valueNoise(u * inv40, v * inv40, L.bgSeed);
                const float n2 = valueNoise(u * inv10, v * inv10, L.bgSeed + 1);
                const float n3 = valueNoise(u * inv4, v * inv4, L.bgSeed + 2);
                const float val = 0.55f * n1 + 0.3f * n2 + 0.15f * n3;
                const float gu = std::fabs(u - grid * std::floor(u / grid + 0.5f));
                const float gv = std::fabs(v - grid * std::floor(v / grid + 0.5f));
                const float line = std::clamp(1.5f * s - std::min(gu, gv), 0.0f, 1.0f);
                const float lum = (0.25f + 0.75f * val) * (1.0f - 0.55f * line);
                r = baseR * lum * (0.8f + 0.4f * n2);
                g = baseG * lum;
                b = baseB * lum * (1.2f - 0.4f * n1);

                // --- objects ---
                for (size_t i = 0; i < L.objects.size(); ++i) {
                    const Object& o = L.objects[i];
                    const ObjState& st = states[i];
                    const float dx = px - st.cx, dy = py - st.cy;
                    if (std::fabs(dx) > o.rx + o.ry + 2 || std::fabs(dy) > o.rx + o.ry + 2) continue;
                    const float lx = dx * st.cosA + dy * st.sinA;
                    const float ly = -dx * st.sinA + dy * st.cosA;
                    float dist;
                    if (o.shape == 0) {
                        dist = std::sqrt(lx * lx + ly * ly) - o.rx;
                    } else {
                        const float qx = std::fabs(lx) - o.rx, qy = std::fabs(ly) - o.ry;
                        const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
                        dist = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f);
                    }
                    const float cov = std::clamp(0.5f - dist, 0.0f, 1.0f) * o.alpha;
                    if (cov <= 0.0f) continue;
                    const float tn = valueNoise(lx / (6.0f * s), ly / (6.0f * s), o.texSeed);
                    const int cxI = static_cast<int>(std::floor(lx / (14.0f * s)));
                    const int cyI = static_cast<int>(std::floor(ly / (14.0f * s)));
                    const float stripe = ((cxI + cyI) & 1) ? 1.0f : 0.55f;
                    const float rim = dist > -3.0f * s ? 0.35f : 1.0f;
                    const float k = stripe * (0.65f + 0.35f * tn) * rim;
                    r += (o.r * k - r) * cov;
                    g += (o.g * k - g) * cov;
                    b += (o.b * k - b) * cov;
                }
    };

    const int aa = aa_;
    const float invN = 1.0f / static_cast<float>(aa * aa);
    auto rows = [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            uint8_t* d = out.row(y);
            for (int x = 0; x < width_; ++x, d += 4) {
                float r = 0, g = 0, b = 0;
                for (int sy = 0; sy < aa; ++sy)
                    for (int sx = 0; sx < aa; ++sx) {
                        const float ox = (sx + 0.5f) / aa - 0.5f, oy = (sy + 0.5f) / aa - 0.5f;
                        float sr, sg, sb;
                        shade(static_cast<float>(x) + ox, static_cast<float>(y) + oy, sr, sg, sb);
                        r += sr;
                        g += sg;
                        b += sb;
                    }
                r *= invN;
                g *= invN;
                b *= invN;
                r *= fade;
                g *= fade;
                b *= fade;

                // --- static HUD ---
                if (game) {  // crosshair: white bars with a dark outline, gap in the middle
                    const int dx = x - width_ / 2, dy = y - height_ / 2;
                    const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
                    const bool bar = (ay <= crossT && ax >= 4 && ax <= crossC) || (ax <= crossT && ay >= 4 && ay <= crossC);
                    const bool edge = (ay <= crossT + 1 && ax >= 3 && ax <= crossC + 1) ||
                                      (ax <= crossT + 1 && ay >= 3 && ay <= crossC + 1);
                    if (bar) { r = 1.0f; g = 1.0f; b = 1.0f; }
                    else if (edge) { r *= 0.2f; g *= 0.2f; b *= 0.2f; }
                }
                if (x >= hudX0 && x < hudX1 && y >= hudY0 && y < hudY1) {
                    const int cx = static_cast<int>((x - hudX0) / cellW);
                    const int cy = static_cast<int>((y - hudY0) / cellH);
                    const float lxc = std::fmod(static_cast<float>(x - hudX0), cellW);
                    const float lyc = std::fmod(static_cast<float>(y - hudY0), cellH);
                    const bool glyph = (hash3(cx, cy, 99u) & 3u) != 0 && lxc > 1.5f * s && lxc < 6.0f * s &&
                                       lyc > 2.0f * s && lyc < 10.0f * s;
                    r = glyph ? 0.95f : 0.05f;
                    g = glyph ? 0.95f : 0.07f;
                    b = glyph ? 0.85f : 0.10f;
                }
                if (translucent && x >= tp.x0 && x < tp.x1 && y >= tp.y0 && y < tp.y1) {
                    const int cx = static_cast<int>((x - tp.x0) / tpCellW);
                    const int cy = static_cast<int>((y - tp.y0) / tpCellH);
                    const float lxc = std::fmod(static_cast<float>(x - tp.x0), tpCellW);
                    const float lyc = std::fmod(static_cast<float>(y - tp.y0), tpCellH);
                    const bool glyph = (hash3(cx, cy, 4242u) & 3u) != 0 &&
                                       ((lxc > 2.0f * s && lxc < 4.5f * s && lyc > 3.0f * s && lyc < 13.0f * s) ||
                                        (lxc > 2.0f * s && lxc < 8.0f * s && lyc > 7.0f * s && lyc < 9.5f * s));
                    r = 0.55f * r + 0.45f * 0.02f;
                    g = 0.55f * g + 0.45f * 0.04f;
                    b = 0.55f * b + 0.45f * 0.08f;
                    if (glyph) {
                        r = 0.4f * r + 0.6f * 1.0f;
                        g = 0.4f * g + 0.6f * 0.95f;
                        b = 0.4f * b + 0.6f * 0.6f;
                    }
                }
                if (x >= sub.x0 && x < sub.x1 && y >= sub.y0 && y < sub.y1) {
                    const int cx = static_cast<int>((x - sub.x0) / subCellW);
                    const float lxc = std::fmod(static_cast<float>(x - sub.x0), subCellW);
                    const float lyc = static_cast<float>(y - sub.y0);
                    const uint32_t h = hash3(cx, 7, 1234u);
                    const bool space = (h & 7u) == 0u;
                    // Two strokes per glyph: a vertical bar and a horizontal bar at a glyph dependent height.
                    const float barY = (4.0f + static_cast<float>((h >> 3) & 7u)) * s;
                    const bool vert = lxc > 3.0f * s && lxc < 6.0f * s && lyc > 3.0f * s && lyc < subCellH - 3.0f * s;
                    const bool horz = lxc > 1.0f * s && lxc < 10.0f * s && lyc > barY && lyc < barY + 3.0f * s;
                    const bool vertE = lxc > 2.0f * s && lxc < 7.0f * s && lyc > 2.0f * s && lyc < subCellH - 2.0f * s;
                    const bool horzE = lxc > 0.0f && lxc < 11.0f * s && lyc > barY - 1.0f * s && lyc < barY + 4.0f * s;
                    if (!space && (vert || horz)) {
                        r = 1.0f; g = 1.0f; b = 0.95f;
                    } else if (!space && (vertE || horzE)) {
                        r *= 0.15f; g *= 0.15f; b *= 0.15f;
                    }
                }
                d[0] = toByte(r);
                d[1] = toByte(g);
                d[2] = toByte(b);
                d[3] = 255;
            }
        }
    };
    if (pool) pool->parallelFor(height_, rows, 8);
    else rows(0, height_);
}

}  // namespace gfg
