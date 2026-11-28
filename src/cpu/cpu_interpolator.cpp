#include "cpu/cpu_interpolator.hpp"

#include "cpu/cpu_math.hpp"

#include <cmath>
#include <cstring>
#include <thread>

#include "garlyfg/timer.hpp"
#include "nn/refine.hpp"

namespace gfg {

namespace {

struct V2 {
    float x = 0, y = 0;
};
constexpr float kNoSelection = 1e6f;  // "no previous selection" (far from every candidate)
inline V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
inline V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
inline V2 operator*(V2 a, float s) { return {a.x * s, a.y * s}; }
inline V2 operator-(V2 a) { return {-a.x, -a.y}; }
inline float len(V2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }

// Mean absolute luma difference between the block at (ox,oy) in A and (ox+vx, oy+vy) in B.
float blockSAD(const ImageF32& A, const ImageF32& B, int ox, int oy, int vx, int vy, int bs) {
    float s = 0.0f;
    const bool inside = ox >= 0 && oy >= 0 && ox + bs <= A.width && oy + bs <= A.height && ox + vx >= 0 &&
                        oy + vy >= 0 && ox + vx + bs <= B.width && oy + vy + bs <= B.height;
    if (inside) {
        for (int y = 0; y < bs; ++y) {
            const float* ra = A.row(oy + y) + ox;
            const float* rb = B.row(oy + y + vy) + ox + vx;
            for (int x = 0; x < bs; ++x) s += std::fabs(ra[x] - rb[x]);
        }
    } else {
        for (int y = 0; y < bs; ++y)
            for (int x = 0; x < bs; ++x)
                s += std::fabs(A.clamped(ox + x, oy + y) - B.clamped(ox + x + vx, oy + y + vy));
    }
    return s / static_cast<float>(bs * bs);
}

// The 4 grid vectors around full-resolution position p (full-res pixels) + bilinear weights.
struct FlowCorners {
    V2 c[4];  // (x0,y0) (x1,y0) (x0,y1) (x1,y1)
    float fx, fy;
    V2 bilinear() const {
        const V2 top = c[0] + (c[1] - c[0]) * fx;
        const V2 bot = c[2] + (c[3] - c[2]) * fx;
        return top + (bot - top) * fy;
    }
};

inline FlowCorners flowCorners(const FlowField& f, V2 p, float cellSize, float scale) {
    const float gx = p.x / cellSize - 0.5f;
    const float gy = p.y / cellSize - 0.5f;
    const float fx0 = std::floor(gx), fy0 = std::floor(gy);
    const int x0 = static_cast<int>(fx0), y0 = static_cast<int>(fy0);
    FlowCorners k;
    k.fx = gx - fx0;
    k.fy = gy - fy0;
    const FlowVec& a = f.clampedAt(x0, y0);
    const FlowVec& b = f.clampedAt(x0 + 1, y0);
    const FlowVec& c = f.clampedAt(x0, y0 + 1);
    const FlowVec& d = f.clampedAt(x0 + 1, y0 + 1);
    k.c[0] = {a.x * scale, a.y * scale};
    k.c[1] = {b.x * scale, b.y * scale};
    k.c[2] = {c.x * scale, c.y * scale};
    k.c[3] = {d.x * scale, d.y * scale};
    return k;
}

// Bilinear sample of a block-grid flow field at full-resolution position p.
// Returns the vector in full-resolution pixels.
inline V2 sampleFlow(const FlowField& f, V2 p, float cellSize, float scale) {
    return flowCorners(f, p, cellSize, scale).bilinear();
}

// Bilinear RGBA sample, clamp-to-edge, pixel centers at integer coordinates.
inline void sampleColor(const ImageRGBA8& img, float x, float y, float out[4]) {
    x = std::clamp(x, 0.0f, static_cast<float>(img.width - 1));
    y = std::clamp(y, 0.0f, static_cast<float>(img.height - 1));
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, img.width - 1), y1 = std::min(y0 + 1, img.height - 1);
    const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    const uint8_t* a = img.at(x0, y0);
    const uint8_t* b = img.at(x1, y0);
    const uint8_t* c = img.at(x0, y1);
    const uint8_t* d = img.at(x1, y1);
    for (int i = 0; i < 4; ++i) {
        const float top = a[i] + (b[i] - a[i]) * fx;
        const float bot = c[i] + (d[i] - c[i]) * fx;
        out[i] = top + (bot - top) * fy;
    }
}

// Lanczos-3 RGBA sample (6x6 taps, normalized), clamp-to-edge. Sharper than Catmull-Rom: the interpolated
// frame averages two resampled images, so every bit of kernel blur shows on thin lines (objects +0.85 dB).
inline void sampleColorLanczos(const ImageRGBA8& img, float x, float y, float out[4]) {
    x = std::clamp(x, 0.0f, static_cast<float>(img.width - 1));
    y = std::clamp(y, 0.0f, static_cast<float>(img.height - 1));
    const float fx0 = std::floor(x), fy0 = std::floor(y);
    const int x0 = static_cast<int>(fx0), y0 = static_cast<int>(fy0);
    float wx[6], wy[6], sx = 0, sy = 0;
    for (int i = 0; i < 6; ++i) {
        wx[i] = lanczos3(x - (fx0 + i - 2));
        wy[i] = lanczos3(y - (fy0 + i - 2));
        sx += wx[i];
        sy += wy[i];
    }
    float acc[4] = {0, 0, 0, 0};
    for (int j = 0; j < 6; ++j) {
        const int yy = std::clamp(y0 - 2 + j, 0, img.height - 1);
        for (int i = 0; i < 6; ++i) {
            const float w = wy[j] * wx[i];
            const uint8_t* c = img.at(std::clamp(x0 - 2 + i, 0, img.width - 1), yy);
            for (int k = 0; k < 4; ++k) acc[k] += w * c[k];
        }
    }
    const float inv = 1.0f / (sx * sy);
    for (int k = 0; k < 4; ++k) out[k] = acc[k] * inv;
}

void roundToHalf(ImageF32& img) {
    for (float& v : img.data) v = toHalfPrecision(v);
}

float median9(float* v) {
    // partial selection sort up to the middle element
    for (int i = 0; i <= 4; ++i) {
        int m = i;
        for (int j = i + 1; j < 9; ++j)
            if (v[j] < v[m]) m = j;
        std::swap(v[i], v[m]);
    }
    return v[4];
}

}  // namespace

CpuInterpolator::CpuInterpolator() = default;
CpuInterpolator::~CpuInterpolator() = default;

std::string CpuInterpolator::name() const {
    return "CPU (" + std::to_string(pool_ ? pool_->threadCount() : 1u) + " thread)";
}

std::string CpuInterpolator::deviceName() const {
    return "CPU x" + std::to_string(std::thread::hardware_concurrency());
}

bool CpuInterpolator::initialize(int width, int height, const FGSettings& s, std::string* error) {
    if (width < 16 || height < 16) {
        if (error) *error = "çözünürlük çok küçük (min 16x16)";
        return false;
    }
    width_ = width;
    height_ = height;
    settings_ = s;
    params_ = resolveMotionParams(s, width, height);
    pool_ = std::make_unique<ThreadPool>(s.cpuThreads);
    fwdLevels_.assign(params_.levels, FlowField{});
    bwdLevels_.assign(params_.levels, FlowField{});
    reset();
    return true;
}

void CpuInterpolator::reset() {
    count_ = 0;
    newest_ = 1;
    sceneCut_ = false;
    hasTemporal_ = false;
    stats_ = InterpStats{};
    forgetSelection();
}

void CpuInterpolator::forgetSelection() {
    prevSel_.assign(static_cast<size_t>(width_) * height_ * 2, kNoSelection);
    selRead_.assign(prevSel_.size(), kNoSelection);
}

void CpuInterpolator::buildPyramid(const ImageRGBA8& src, Pyramid& p) {
    // The GPU stores luma as R16_FLOAT: round every level exactly like a float16 store would.
    p.levels.resize(params_.levels);
    toLuma(src, p.levels[0], pool_.get());
    roundToHalf(p.levels[0]);
    for (int l = 1; l < params_.levels; ++l) {
        downsample2x(p.levels[l - 1], p.levels[l]);
        roundToHalf(p.levels[l]);
    }
}

bool CpuInterpolator::pushFrame(const ImageRGBA8& frame) {
    if (frame.width != width_ || frame.height != height_) return false;
    Timer timer;
    newest_ ^= 1;
    frames_[newest_] = frame;
    buildPyramid(frames_[newest_], pyramids_[newest_]);
    count_ = std::min(count_ + 1, 2);
    stats_.uploadMs = timer.ms();
    if (count_ < 2) return false;

    timer.reset();
    const int prev = newest_ ^ 1;
    // Temporal predictor: the previous pair's (median filtered) flow seeds the finest-level search.
    // Skipped after a scene cut, where the old motion is meaningless.
    const bool temporal = hasTemporal_ && !sceneCut_;
    if (temporal) {
        prevFwd_ = fwd_;
        prevBwd_ = bwd_;
    }
    estimateFlow(pyramids_[prev], pyramids_[newest_], fwdLevels_, fwd_, temporal ? &prevFwd_ : nullptr);
    estimateFlow(pyramids_[newest_], pyramids_[prev], bwdLevels_, bwd_, temporal ? &prevBwd_ : nullptr);
    hasTemporal_ = true;
    if (temporal) temporalSmooth();
    consistency();
    // The GPU interpolation pass reads the vectors from R16G16_FLOAT textures: mirror that rounding.
    for (FlowField* src : {&fwd_, &bwd_}) {
        FlowField& dst = (src == &fwd_) ? fwdH_ : bwdH_;
        dst = *src;
        for (FlowVec& v : dst.v) {
            v.x = toHalfPrecision(v.x);
            v.y = toHalfPrecision(v.y);
        }
    }
    staticMask();
    stats_.motionMs = timer.ms();
    stats_.gpuTimes = false;
    return true;
}

// Static overlay mask (Phase 7), see FGSettings::hudProtection. Mirrors the GPU StaticMain kernel.
void CpuInterpolator::staticMask() {
    static_.resize(width_, height_);
    const ImageF32& LA = pyramids_[newest_ ^ 1].levels[0];
    const ImageF32& LB = pyramids_[newest_].levels[0];
    const FGSettings& S = settings_;
    const float cell = params_.cellSize(), scale = params_.flowScale();
    const float invW = 1.0f / static_cast<float>(width_), invH = 1.0f / static_cast<float>(height_);
    pool_->parallelFor(height_, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float* o = static_.row(y);
            for (int x = 0; x < width_; ++x) {
                float st = 0.0f;
                const float u = (x + 0.5f) * invW, v = (y + 0.5f) * invH;
                for (int i = 0; i < S.hudRectCount && i < FGSettings::kMaxHudRects; ++i) {
                    const FGSettings::HudRect& r = S.hudRects[i];
                    if (u >= r.x0 && u < r.x1 && v >= r.y0 && v < r.y1) st = 1.0f;
                }
                if (st == 0.0f && S.hudProtection) {
                    const bool self = std::fabs(LA.clamped(x, y) - LB.clamped(x, y)) < S.hudStaticTau;
                    const V2 f = sampleFlow(fwdH_, {static_cast<float>(x), static_cast<float>(y)}, cell, scale);
                    if (self && len(f) > 1.0f) {
                        int cnt = 0;
                        float s0 = 0.0f, sf = 0.0f;
                        for (int j = -1; j <= 1; ++j)
                            for (int i = -1; i <= 1; ++i) {
                                const float a = LA.clamped(x + i, y + j);
                                const float d0 = std::fabs(a - LB.clamped(x + i, y + j));
                                cnt += d0 < S.hudStaticTau ? 1 : 0;
                                s0 += d0;
                                sf += std::fabs(a - LB.bilinear(x + i + f.x, y + j + f.y));
                            }
                        st = (cnt >= S.hudMinNeighbours && s0 < S.hudRatio * sf) ? 1.0f : 0.0f;
                    }
                }
                o[x] = st;
            }
        }
    });
}

void CpuInterpolator::estimateFlow(const Pyramid& src, const Pyramid& dst, std::vector<FlowField>& levels,
                                   FlowField& out, const FlowField* temporal) {
    const MotionParams& P = params_;
    const int bs = P.blockSize;
    for (int l = P.coarsestLevel(); l >= P.finestLevel; --l) {
        const ImageF32& A = src.levels[l];
        const ImageF32& B = dst.levels[l];
        FlowField& f = levels[l];
        f.resize((A.width + bs - 1) / bs, (A.height + bs - 1) / bs);
        tmp_.resize(f.gw, f.gh);
        const FlowField* parent = (l < P.coarsestLevel()) ? &levels[l + 1] : nullptr;
        const bool finest = (l == P.finestLevel);

        // Pass 1: integer search seeded by the parent level -> tmp_
        pool_->parallelFor(f.gh, [&](int y0, int y1) {
            for (int by = y0; by < y1; ++by) {
                for (int bx = 0; bx < f.gw; ++bx) {
                    const int ox = bx * bs, oy = by * bs;
                    float predX = 0, predY = 0;
                    int bestX = 0, bestY = 0;
                    float bestCost = 1e30f;
                    auto cost = [&](int vx, int vy) {
                        return blockSAD(A, B, ox, oy, vx, vy, bs) +
                               P.lambda * (std::fabs(vx - predX) + std::fabs(vy - predY));
                    };
                    auto tryV = [&](int vx, int vy) {
                        const float c = cost(vx, vy);
                        if (c < bestCost) { bestCost = c; bestX = vx; bestY = vy; }
                    };
                    if (parent) {
                        const int px = std::min(bx >> 1, parent->gw - 1);
                        const int py = std::min(by >> 1, parent->gh - 1);
                        const FlowVec& p0 = parent->at(px, py);
                        const FlowVec& pnx = parent->clampedAt(px + ((bx & 1) ? 1 : -1), py);
                        const FlowVec& pny = parent->clampedAt(px, py + ((by & 1) ? 1 : -1));
                        predX = p0.x * 2.0f;
                        predY = p0.y * 2.0f;
                        const int cands[4][2] = {
                            {static_cast<int>(std::lround(p0.x * 2)), static_cast<int>(std::lround(p0.y * 2))},
                            {static_cast<int>(std::lround(pnx.x * 2)), static_cast<int>(std::lround(pnx.y * 2))},
                            {static_cast<int>(std::lround(pny.x * 2)), static_cast<int>(std::lround(pny.y * 2))},
                            {0, 0}};
                        for (const auto& c : cands) tryV(c[0], c[1]);
                        if (temporal && finest) {
                            const FlowVec& tv = temporal->clampedAt(bx, by);
                            tryV(static_cast<int>(std::floor(tv.x + 0.5f)), static_cast<int>(std::floor(tv.y + 0.5f)));
                        }
                        const int r = P.refineRadius;
                        const int cx = bestX, cy = bestY;
                        for (int dy = -r; dy <= r; ++dy)
                            for (int dx = -r; dx <= r; ++dx)
                                if (dx != 0 || dy != 0) tryV(cx + dx, cy + dy);
                        // Fast-motion rescue: still a poor match -> exhaustive search around the best vector.
                        // Not on the finest level: it holds ~3/4 of all blocks (GPU: one triggering block stalls
                        // its whole wave) and the motion is already found one level up.
                        const float sad = bestCost - P.lambda * (std::fabs(bestX - predX) + std::fabs(bestY - predY));
                        if (P.rescueRadius > 0 && !finest && sad > P.rescueThreshold) {
                            const int R2 = std::max(P.rescueRadius, std::min(24, P.rescueCoverage >> l));
                            const int wx = bestX, wy = bestY;
                            for (int dy = -R2; dy <= R2; ++dy)
                                for (int dx = -R2; dx <= R2; ++dx) tryV(wx + dx, wy + dy);
                        }
                    } else {
                        const int R = P.coarseRadius;
                        for (int dy = -R; dy <= R; ++dy)
                            for (int dx = -R; dx <= R; ++dx) tryV(dx, dy);
                    }
                    FlowVec& o = tmp_.at(bx, by);
                    o.x = static_cast<float>(bestX);
                    o.y = static_cast<float>(bestY);
                    o.cost = bestCost;
                    o.flag = 0;
                }
            }
        });

        // Performance preset: above the finest level the search result is used as is (no propagation).
        if (P.light && !finest) {
            f.v = tmp_.v;
            continue;
        }

        // Pass 2: propagation - adopt a 4-neighbour vector if it matches this block better.
        // Fixes outliers caused by periodic textures / aliasing on coarse levels.
        pool_->parallelFor(f.gh, [&](int y0, int y1) {
            for (int by = y0; by < y1; ++by) {
                for (int bx = 0; bx < f.gw; ++bx) {
                    const int ox = bx * bs, oy = by * bs;
                    float predX = 0, predY = 0;
                    if (parent) {
                        const FlowVec& p0 = parent->at(std::min(bx >> 1, parent->gw - 1), std::min(by >> 1, parent->gh - 1));
                        predX = p0.x * 2.0f;
                        predY = p0.y * 2.0f;
                    }
                    // Robust smoothness prior: 3x3 median of this level's search results. Where a periodic
                    // texture or the aperture problem makes several vectors match equally well, the one that
                    // agrees with the neighbourhood wins; at object edges the median keeps the majority side.
                    float xs[9], ys[9];
                    int n9 = 0;
                    for (int j = -1; j <= 1; ++j)
                        for (int i = -1; i <= 1; ++i) {
                            const FlowVec& q = tmp_.clampedAt(bx + i, by + j);
                            xs[n9] = q.x;
                            ys[n9] = q.y;
                            ++n9;
                        }
                    const float mx = median9(xs), my = median9(ys);
                    const float ln = P.neighborLambda;
                    auto cost = [&](int vx, int vy) {
                        return blockSAD(A, B, ox, oy, vx, vy, bs) +
                               P.lambda * (std::fabs(vx - predX) + std::fabs(vy - predY)) +
                               ln * (std::fabs(vx - mx) + std::fabs(vy - my));
                    };
                    const FlowVec& own = tmp_.at(bx, by);
                    int bestX = static_cast<int>(own.x), bestY = static_cast<int>(own.y);
                    float bestCost = cost(bestX, bestY);
                    // Candidates: the 4 neighbours' search results and the (rounded) median itself.
                    const int nb[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
                    for (int k = 0; k < 5; ++k) {
                        int vx, vy;
                        if (k < 4) {
                            const FlowVec& n = tmp_.clampedAt(bx + nb[k][0], by + nb[k][1]);
                            vx = static_cast<int>(n.x);
                            vy = static_cast<int>(n.y);
                        } else {
                            vx = static_cast<int>(std::floor(mx + 0.5f));
                            vy = static_cast<int>(std::floor(my + 0.5f));
                        }
                        const float c = cost(vx, vy);
                        if (c < bestCost) { bestCost = c; bestX = vx; bestY = vy; }
                    }
                    FlowVec& o = f.at(bx, by);
                    const float c0 = blockSAD(A, B, ox, oy, bestX, bestY, bs);
                    float fx = static_cast<float>(bestX), fy = static_cast<float>(bestY);
                    if (finest) {
                        // Sub-pixel refinement: parabola through the SAD at -1, 0, +1.
                        const float cl = blockSAD(A, B, ox, oy, bestX - 1, bestY, bs);
                        const float cr = blockSAD(A, B, ox, oy, bestX + 1, bestY, bs);
                        const float cu = blockSAD(A, B, ox, oy, bestX, bestY - 1, bs);
                        const float cd = blockSAD(A, B, ox, oy, bestX, bestY + 1, bs);
                        const float dxDen = cl - 2 * c0 + cr;
                        const float dyDen = cu - 2 * c0 + cd;
                        if (dxDen > 1e-6f) fx += std::clamp(0.5f * (cl - cr) / dxDen, -0.5f, 0.5f);
                        if (dyDen > 1e-6f) fy += std::clamp(0.5f * (cu - cd) / dyDen, -0.5f, 0.5f);
                    }
                    o.x = fx;
                    o.y = fy;
                    o.cost = c0;
                    o.flag = 0;
                }
            }
        });
    }
    medianFilter(levels[P.finestLevel], out);
}

// Temporal flow smoothing (Phase 9), see MotionParams::temporalBlend. Mirrors the GPU median kernel.
void CpuInterpolator::temporalSmooth() {
    const float a = params_.temporalBlend, r = params_.temporalRadius;
    if (a <= 0.0f || r <= 0.0f) return;
    for (auto pr : {std::make_pair(&fwd_, &prevFwd_), std::make_pair(&bwd_, &prevBwd_)}) {
        FlowField& cur = *pr.first;
        const FlowField& old = *pr.second;
        if (old.gw != cur.gw || old.gh != cur.gh) continue;
        for (size_t i = 0; i < cur.v.size(); ++i) {
            const float dx = old.v[i].x - cur.v[i].x, dy = old.v[i].y - cur.v[i].y;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d < r) {
                const float w = a * (1.0f - d / r);
                cur.v[i].x += dx * w;
                cur.v[i].y += dy * w;
            }
        }
    }
}

void CpuInterpolator::medianFilter(const FlowField& in, FlowField& out) {
    out.resize(in.gw, in.gh);
    pool_->parallelFor(in.gh, [&](int y0, int y1) {
        float xs[9], ys[9];
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < in.gw; ++x) {
                int n = 0;
                for (int j = -1; j <= 1; ++j)
                    for (int i = -1; i <= 1; ++i) {
                        const FlowVec& v = in.clampedAt(x + i, y + j);
                        xs[n] = v.x;
                        ys[n] = v.y;
                        ++n;
                    }
                FlowVec& o = out.at(x, y);
                o.x = median9(xs);
                o.y = median9(ys);
                o.cost = in.at(x, y).cost;
                o.flag = 0;
            }
        }
    });
}

void CpuInterpolator::consistency() {
    const int bs = params_.blockSize;
    conf_.assign(static_cast<size_t>(fwd_.gw) * fwd_.gh, 1.0f);
    double costSum = 0.0;
    int bad = 0;
    for (int by = 0; by < fwd_.gh; ++by) {
        for (int bx = 0; bx < fwd_.gw; ++bx) {
            FlowVec& f = fwd_.at(bx, by);
            const float cx = (bx + 0.5f) * bs + f.x;
            const float cy = (by + 0.5f) * bs + f.y;
            const FlowVec& b = bwd_.clampedAt(static_cast<int>(std::floor(cx / bs)), static_cast<int>(std::floor(cy / bs)));
            const float d = std::hypot(f.x + b.x, f.y + b.y);
            const bool inconsistent = d > 1.0f + 0.1f * std::hypot(f.x, f.y);
            f.flag = inconsistent ? 1.0f : 0.0f;
            bad += inconsistent ? 1 : 0;
            float c = std::clamp((settings_.fallbackCost1 - f.cost) / (settings_.fallbackCost1 - settings_.fallbackCost0),
                                 0.0f, 1.0f);
            if (inconsistent) c *= 0.5f;
            conf_[static_cast<size_t>(by) * fwd_.gw + bx] = std::floor(c * 255.0f + 0.5f) / 255.0f;  // R8_UNORM
            costSum += f.cost;
        }
    }
    const int total = std::max(1, fwd_.gw * fwd_.gh);
    stats_.meanCost = static_cast<float>(costSum / total);
    stats_.inconsistentFraction = static_cast<float>(bad) / static_cast<float>(total);
    sceneCut_ = isSceneCut(settings_, stats_.meanCost, stats_.inconsistentFraction);
    stats_.sceneChange = sceneCut_;
}

bool CpuInterpolator::interpolate(float t, ImageRGBA8* out) {
    if (count_ < 2) return false;
    Timer timer;
    ImageRGBA8& dst = out ? *out : scratch_;
    if (dst.width != width_ || dst.height != height_) dst.resize(width_, height_);
    // t in (1, 2]: extrapolation (Phase 14) - a frame after the newest one, predicted from the motion A -> B.
    t = std::clamp(t, 0.0f, 2.0f);

    const ImageRGBA8& A = frames_[newest_ ^ 1];
    const ImageRGBA8& B = frames_[newest_];

    if (sceneCut_) {
        // Scene cut: never blend two unrelated images; show the nearest real frame.
        std::memcpy(dst.pixels.data(), (t < 0.5f ? A : B).pixels.data(), dst.pixels.size());
        forgetSelection();  // the next pair's motion is unrelated
        stats_.interpMs = timer.ms();
        return true;
    }

    const ImageF32& LA = pyramids_[newest_ ^ 1].levels[0];
    const ImageF32& LB = pyramids_[newest_].levels[0];
    const float cell = params_.cellSize();
    const float scale = params_.flowScale();
    const float tau = settings_.occlusionTau;
    const float invTau2 = 1.0f / (tau * tau);
    const float t1 = 1.0f - t;
    static const V2 kStencil[5] = {{0, 0}, {2, 0}, {-2, 0}, {0, 2}, {0, -2}};
    constexpr int kNumCands = 13;
    constexpr float kCornerDevThreshold = 0.75f;  // full-res px; keep in sync with the HLSL interp kernel
    // Selection hysteresis (keep in sync with HLSL): bonus in luma-SAD units for a candidate within
    // kHysteresisRadius px of the previous frame's choice. Measured: 0.05 gains on every AA scene.
    constexpr float kHysteresisBonus = 0.05f, kHysteresisRadius = 0.5f;
    static const V2 kRefine[8] = {{0.5f, 0}, {-0.5f, 0}, {0, 0.5f}, {0, -0.5f},
                                  {0.5f, 0.5f}, {-0.5f, 0.5f}, {0.5f, -0.5f}, {-0.5f, -0.5f}};
    constexpr float kRefineMargin = 0.04f;
    // Neighbour candidates at motion edges (keep in sync with HLSL): the vectors the pixels 2 px left / right /
    // up / down chose for the previous generated frame. Spreads a good vector found next door.
    constexpr int kNeighbourStep = 2;
    constexpr float kNeighbourMargin = 0.03f;  // a neighbour's vector must win by this (640x360 rotate needs it)
    prevSel_.swap(selRead_);  // read the previous frame's choices, write this frame's

    pool_->parallelFor(height_, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            uint8_t* d = dst.row(y);
            for (int x = 0; x < width_; ++x, d += 4) {
                const V2 p{static_cast<float>(x), static_cast<float>(y)};
                const FlowCorners fc = flowCorners(fwdH_, p, cell, scale);
                const FlowCorners bc = flowCorners(bwdH_, p, cell, scale);
                const V2 F = fc.bilinear();
                const V2 Bk = bc.bilinear();
                // Candidates: smooth (bilinear) vectors, fixed-point re-samples, zero, and the pure
                // corner vectors (keeps foreground / background vectors separate at object edges).
                V2 cands[kNumCands];
                cands[0] = F;
                cands[1] = -Bk;
                cands[2] = sampleFlow(fwdH_, p - F * t, cell, scale);
                cands[3] = -sampleFlow(bwdH_, p + (-Bk) * t1, cell, scale);
                cands[4] = {0, 0};
                float cornerDev = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    cands[5 + k] = fc.c[k];
                    cands[9 + k] = -bc.c[k];
                    cornerDev = std::max(cornerDev, std::max(len(fc.c[k] - F), len(bc.c[k] - Bk)));
                }
                // Candidate pruning: where the 4 grid vectors agree (smooth motion, most of the frame)
                // the corner candidates equal the bilinear one, so only motion edges pay for all 13.
                int numCands = cornerDev > kCornerDevThreshold ? kNumCands : 5;
                if (params_.light) {  // Performance preset: F, -Bk and zero only
                    cands[2] = {0, 0};
                    numCands = 3;
                }

                // Pick the candidate whose two endpoints match best (bidirectional matching). Temporal
                // hysteresis: the vector this pixel used in the previous generated frame gets a small bonus,
                // so near-ties do not switch candidates from frame to frame.
                float* sel = &prevSel_[(static_cast<size_t>(y) * width_ + x) * 2];
                const float* own = &selRead_[(static_cast<size_t>(y) * width_ + x) * 2];
                const V2 prevV{own[0], own[1]};
                int best = 0;
                float bestErr = 1e30f;
                for (int c = 0; c < numCands; ++c) {
                    const V2 pa = p - cands[c] * t;
                    const V2 pb = p + cands[c] * t1;
                    float e = 0.0f;
                    for (const V2& o : kStencil)
                        e += std::fabs(LA.bilinear(pa.x + o.x, pa.y + o.y) - LB.bilinear(pb.x + o.x, pb.y + o.y));
                    if (len(cands[c] - prevV) < kHysteresisRadius) e -= kHysteresisBonus;
                    if (e < bestErr) { bestErr = e; best = c; }
                }
                V2 chosen = cands[best];
                if (numCands == kNumCands) {  // motion edges only (all pixels lowered fade SSIM below a blend)
                    static const int kOff[4][2] = {{kNeighbourStep, 0}, {-kNeighbourStep, 0}, {0, kNeighbourStep},
                                                   {0, -kNeighbourStep}};
                    for (const auto& o4 : kOff) {
                        const int nx = std::clamp(x + o4[0], 0, width_ - 1), ny = std::clamp(y + o4[1], 0, height_ - 1);
                        const float* q = &selRead_[(static_cast<size_t>(ny) * width_ + nx) * 2];
                        if (q[0] > 0.5f * kNoSelection) continue;
                        const V2 cv{q[0], q[1]};
                        const V2 qa = p - cv * t;
                        const V2 qb = p + cv * t1;
                        float e = kNeighbourMargin;
                        for (const V2& o : kStencil)
                            e += std::fabs(LA.bilinear(qa.x + o.x, qa.y + o.y) - LB.bilinear(qb.x + o.x, qb.y + o.y));
                        if (len(cv - prevV) < kHysteresisRadius) e -= kHysteresisBonus;
                        if (e < bestErr) { bestErr = e; chosen = cv; }
                    }
                }
                // Static overlay pixel: keep it in place (both frames agree there).
                const bool isStatic = static_.row(y)[x] > 0.5f;
                // Edge refinement: where the block vectors disagree (motion edge), also try the chosen vector
                // moved by half a pixel in 8 directions; a refinement must win by kRefineMargin.
                if (numCands == kNumCands) {
                    const V2 base = chosen;
                    for (const V2& o8 : kRefine) {
                        const V2 cv = base + o8;
                        const V2 qa = p - cv * t;
                        const V2 qb = p + cv * t1;
                        float e = kRefineMargin;
                        for (const V2& o : kStencil)
                            e += std::fabs(LA.bilinear(qa.x + o.x, qa.y + o.y) - LB.bilinear(qb.x + o.x, qb.y + o.y));
                        if (len(cv - prevV) < kHysteresisRadius) e -= kHysteresisBonus;
                        if (e < bestErr) { bestErr = e; chosen = cv; }
                    }
                }
                const V2 v = isStatic ? V2{0, 0} : chosen;
                sel[0] = v.x;
                sel[1] = v.y;
                const V2 pa = p - v * t;
                const V2 pb = p + v * t1;

                // Occlusion aware weights: a side is trusted if its own flow agrees with v.
                const float cA = len(sampleFlow(fwdH_, pa, cell, scale) - v);
                const float cB = len(-sampleFlow(bwdH_, pb, cell, scale) - v);
                float wA = t1 / (1.0f + cA * cA * invTau2);
                float wB = t / (1.0f + cB * cB * invTau2);
                // Disocclusion at the frame border: a side whose source position lies outside its frame
                // (content entering / leaving the view) is unknown, the other side is used alone.
                {
                    const float W = static_cast<float>(width_ - 1) + 0.5f, H = static_cast<float>(height_ - 1) + 0.5f;
                    const bool outA = pa.x < -0.5f || pa.y < -0.5f || pa.x > W || pa.y > H;
                    const bool outB = pb.x < -0.5f || pb.y < -0.5f || pb.x > W || pb.y > H;
                    if (outA && !outB) { wA = 0.0f; wB = std::max(wB, 1e-3f); }
                    if (outB && !outA) { wB = 0.0f; wA = std::max(wA, 1e-3f); }
                }
                if (isStatic) {
                    wA = t1;
                    wB = t;
                } else if (len(v) > 0.5f) {
                    // A moving sample must not come from a static overlay pixel of its frame (HUD smear).
                    const int ax = std::clamp(static_cast<int>(pa.x + 0.5f), 0, width_ - 1);
                    const int ay = std::clamp(static_cast<int>(pa.y + 0.5f), 0, height_ - 1);
                    const int bx = std::clamp(static_cast<int>(pb.x + 0.5f), 0, width_ - 1);
                    const int by = std::clamp(static_cast<int>(pb.y + 0.5f), 0, height_ - 1);
                    const bool sA = static_.row(ay)[ax] > 0.5f, sB = static_.row(by)[bx] > 0.5f;
                    if (sA && !sB) { wA = 0.0f; wB = std::max(wB, 1e-3f); }
                    if (sB && !sA) { wB = 0.0f; wA = std::max(wA, 1e-3f); }
                }
                if (t > 1.0f) {
                    // Extrapolation: the newest frame is the source (A lies further back); A only where B's
                    // sample is outside the frame.
                    if (wB > 0.0f || wA <= 0.0f) { wA = 0.0f; wB = 1.0f; } else { wA = 1.0f; wB = 0.0f; }
                }
                if (wA + wB < 1e-3f) { wA = t1; wB = t; }
                const float inv = 1.0f / (wA + wB);

                float ca[4], cb[4];
                if (params_.light) {  // Performance preset: bilinear colour fetches
                    sampleColor(A, pa.x, pa.y, ca);
                    sampleColor(B, pb.x, pb.y, cb);
                } else {
                    sampleColorLanczos(A, pa.x, pa.y, ca);
                    sampleColorLanczos(B, pb.x, pb.y, cb);
                }
                // Low-confidence fallback (Phase 8): move towards the nearest real frame.
                float fbw = 0.0f;
                const uint8_t* nearPx = (t < 0.5f ? A : B).row(y) + x * 4;
                if (settings_.fallbackStrength > 0.0f && !isStatic) {
                    const float gx = p.x / cell - 0.5f, gy = p.y / cell - 0.5f;
                    const float fx0 = std::floor(gx), fy0 = std::floor(gy);
                    const int x0 = static_cast<int>(fx0), y0b = static_cast<int>(fy0);
                    const float fx = gx - fx0, fy = gy - fy0;
                    auto cf = [&](int bx, int by) {
                        bx = std::clamp(bx, 0, fwd_.gw - 1);
                        by = std::clamp(by, 0, fwd_.gh - 1);
                        return conf_[static_cast<size_t>(by) * fwd_.gw + bx];
                    };
                    const float top = cf(x0, y0b) + (cf(x0 + 1, y0b) - cf(x0, y0b)) * fx;
                    const float bot = cf(x0, y0b + 1) + (cf(x0 + 1, y0b + 1) - cf(x0, y0b + 1)) * fx;
                    fbw = (1.0f - (top + (bot - top) * fy)) * settings_.fallbackStrength;
                }
                for (int i = 0; i < 4; ++i) {
                    float val = (wA * ca[i] + wB * cb[i]) * inv;
                    val += (static_cast<float>(nearPx[i]) - val) * fbw;
                    d[i] = static_cast<uint8_t>(std::clamp(val + 0.5f, 0.0f, 255.0f));
                }
            }
        }
    }, 4);
    if (settings_.neuralRefine && !params_.light) {
        // Neural refinement (Phase 16, experimental).
        refineTmp_ = dst;
        nn::refine(refineTmp_, A, B, dst, pool_.get());
    }
    stats_.interpMs = timer.ms();
    stats_.readbackMs = 0.0;
    return true;
}

bool CpuInterpolator::readFlow(FlowDebug& out) {
    if (count_ < 2) return false;
    out.gridWidth = fwd_.gw;
    out.gridHeight = fwd_.gh;
    out.cellSize = params_.cellSize();
    out.xy.resize(static_cast<size_t>(fwd_.gw) * fwd_.gh * 2);
    const float scale = params_.flowScale();
    for (size_t i = 0; i < fwd_.v.size(); ++i) {
        out.xy[i * 2] = fwd_.v[i].x * scale;
        out.xy[i * 2 + 1] = fwd_.v[i].y * scale;
    }
    return true;
}

}  // namespace gfg
