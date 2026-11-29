#include "d3d11/d3d11_shaders.hpp"

// The kernels mirror src/cpu/cpu_interpolator.cpp step by step. Keep them in sync.

namespace gfg::d3d11shaders {

const char* const kCommon = R"HLSL(
cbuffer Params : register(b0)
{
    int4   gSizes;    // xy: source size, zw: destination size
    int4   gGrid;     // xy: flow grid size, zw: parent grid size
    int4   gMotion;   // x: block size, y: has parent, z: coarse radius, w: refine radius
    float4 gMotionF;  // x: lambda, y: is finest level, z: motion passes: neighbour-median lambda /
                      //    scene pass: hard inconsistent fraction, w: temporal
    float4 gInterp;   // x: t, y: flow scale (level px -> full px), z: cell size (full px), w: occlusion tau
    float4 gScene;    // x: enabled, y: cost threshold, z: inconsistent fraction threshold, w: hard cost threshold
    float4 gMotion2;  // x: rescue SAD threshold, y: rescue radius (0 = off)
                      // search: z: rescue counters enabled; consistency / interp: z: fallback strength
                      // consistency: w: fallback cost1; interp: w: HDR enabled; gHud... see below
    float4 gHud;      // x: static tau (0 = protection off), y: min unchanged neighbours, z: ratio, w: rect count
    float4 gHudRect[4];  // user static regions, normalized x0 y0 x1 y1
};
)HLSL";

const char* const kLuma = R"HLSL(
Texture2D<float4>  gColor : register(t0);
RWTexture2D<float> gOut   : register(u0);

// SMPTE ST 2084 (PQ) of a luminance normalized to 10000 nits.
float PQ(float y)
{
    const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    float p = pow(saturate(y), m1);
    return pow((c1 + c2 * p) / (1.0 + c3 * p), m2);
}

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gSizes.x || id.y >= (uint)gSizes.y) return;
    float3 c = gColor.Load(int3(id.xy, 0)).rgb;
    float  y = dot(c, float3(0.2126, 0.7152, 0.0722));
    // HDR (Phase 13): scRGB is linear (1.0 = 80 nits) -> perceptual PQ code value, so motion search, scene-cut
    // and static thresholds see the same kind of signal as with gamma encoded SDR.
    gOut[id.xy] = gMotion2.x > 0.5 ? PQ(max(y, 0.0) * (80.0 / 10000.0)) : y;
}
)HLSL";

const char* const kDown = R"HLSL(
Texture2D<float>   gIn  : register(t0);
RWTexture2D<float> gOut : register(u0);

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gSizes.z || id.y >= (uint)gSizes.w) return;
    int2 m = gSizes.xy - 1;
    int2 s = int2(id.xy) * 2;
    float v = gIn.Load(int3(min(s, m), 0))
            + gIn.Load(int3(min(s + int2(1, 0), m), 0))
            + gIn.Load(int3(min(s + int2(0, 1), m), 0))
            + gIn.Load(int3(min(s + int2(1, 1), m), 0));
    gOut[id.xy] = v * 0.25;
}
)HLSL";

const char* const kMotion = R"HLSL(
Texture2D<float>    gA      : register(t0);
Texture2D<float>    gB      : register(t1);
Texture2D<float4>   gParent : register(t2);
Texture2D<float4>   gSearch : register(t3);  // propagation pass input (search result)
Texture2D<float4>   gTemporal : register(t4);  // previous pair's flow (finest grid), valid if gMotionF.w > 0.5
RWTexture2D<float4> gOut    : register(u0);
RWByteAddressBuffer gStats  : register(u1);  // profile only: [2] rescues, [3] eligible blocks

SamplerState        gGather : register(s0);  // clamp sampler; Gather ignores the filter (2x2 point footprint)

float LA(int2 p) { return gA.Load(int3(clamp(p, int2(0, 0), gSizes.xy - 1), 0)); }
float LB(int2 p) { return gB.Load(int3(clamp(p, int2(0, 0), gSizes.xy - 1), 0)); }

// Block size is fixed at 8 (MotionParams::blockSize). The thread's own A block is loaded once into
// registers (gBlockA) and reused for every candidate; candidates fully inside the image skip clamping.
#define BS 8
static float gBlockA[BS * BS];

// 8x8 texels of t at q (fully inside the image) with 16 GatherRed instead of 64 Load: the SAD passes are
// bound by texture instructions. Gather returns (x0,y1) (x1,y1) (x1,y0) (x0,y0) of the 2x2 footprint.
void GatherBlock(Texture2D<float> t, int2 q, out float b[BS * BS])
{
    float2 inv = 1.0 / float2(gSizes.xy);
    [unroll] for (int y = 0; y < BS; y += 2)
        [unroll] for (int x = 0; x < BS; x += 2)
        {
            float4 g = t.GatherRed(gGather, (float2(q + int2(x, y)) + 1.0) * inv);
            b[y * BS + x]           = g.w;
            b[y * BS + x + 1]       = g.z;
            b[(y + 1) * BS + x]     = g.x;
            b[(y + 1) * BS + x + 1] = g.y;
        }
}

bool BlockInside(int2 q) { return all(q >= int2(0, 0)) && all(q + (BS - 1) < gSizes.xy); }

void LoadBlockA(int2 o)
{
    if (BlockInside(o))
    {
        GatherBlock(gA, o, gBlockA);
        return;
    }
    [unroll] for (int y = 0; y < BS; ++y)
        [unroll] for (int x = 0; x < BS; ++x)
            gBlockA[y * BS + x] = LA(o + int2(x, y));
}

float SAD(int2 o, int2 v)
{
    int2 q = o + v;
    float s = 0.0;
    if (BlockInside(q))
    {
        float b[BS * BS];
        GatherBlock(gB, q, b);
        [unroll] for (int i = 0; i < BS * BS; ++i) s += abs(gBlockA[i] - b[i]);  // same order as before
    }
    else
    {
        [unroll] for (int y = 0; y < BS; ++y)
            [unroll] for (int x = 0; x < BS; ++x)
                s += abs(gBlockA[y * BS + x] - LB(q + int2(x, y)));
    }
    return s * (1.0 / (BS * BS));
}

float Cost(int2 o, int2 v, float2 pred)
{
    return SAD(o, v) + gMotionF.x * (abs((float)v.x - pred.x) + abs((float)v.y - pred.y));
}

float2 ParentPred(uint2 id)
{
    if (gMotion.y == 0) return float2(0.0, 0.0);
    return gParent.Load(int3(min(int2(id) >> 1, gGrid.zw - 1), 0)).xy * 2.0;
}

// Fast-motion rescue (Phase 6), done cooperatively: the blocks of a thread group that still match poorly
// are queued in groupshared memory and the whole group searches each one (+-R candidates split over the
// 64 threads). A per-thread exhaustive loop would stall the entire wave for one poor block.
groupshared uint   gsCount;
groupshared int4   gsJob[64];   // xy: block origin, zw: search centre
groupshared float2 gsPred[64];
groupshared float  gsBlk[BS * BS];
groupshared uint   gsMinCost;
groupshared uint   gsMinIdx;

float SADShared(int2 o, int2 v)
{
    int2 q = o + v;
    float s = 0.0;
    if (BlockInside(q))
    {
        float b[BS * BS];
        GatherBlock(gB, q, b);
        [unroll] for (int i = 0; i < BS * BS; ++i) s += abs(gsBlk[i] - b[i]);
    }
    else
    {
        [unroll] for (int y = 0; y < BS; ++y)
            [unroll] for (int x = 0; x < BS; ++x)
                s += abs(gsBlk[y * BS + x] - LB(q + int2(x, y)));
    }
    return s * (1.0 / (BS * BS));
}

// Pass 1: integer search seeded by the parent level.
[numthreads(8, 8, 1)]
void SearchMain(uint3 id : SV_DispatchThreadID, uint gi : SV_GroupIndex)
{
    bool valid = id.x < (uint)gGrid.x && id.y < (uint)gGrid.y;
    if (gi == 0) gsCount = 0;
    GroupMemoryBarrierWithGroupSync();

    int  bs = gMotion.x;
    int2 o = int2(id.xy) * bs;
    float2 pred = float2(0.0, 0.0);
    int2  best = int2(0, 0);
    float bestCost = 1e30;
    bool  rescue = false;
    uint  slot = 0;

    if (valid)
    {
        LoadBlockA(o);
        // Every candidate goes through ONE loop: SAD() is inlined at each call site (HLSL has no calls), and
        // separate candidate / temporal / refinement / full-search loops made this kernel take minutes to compile.
        // Order and strict '<' are those of the separate loops (and of the CPU reference).
        const bool hasParent = gMotion.y != 0;
        int2 cands[5] = { int2(0, 0), int2(0, 0), int2(0, 0), int2(0, 0), int2(0, 0) };
        int  nFirst = 0;             // parent candidates (+ temporal predictor) before the window search
        int  rr = gMotion.z;         // window radius: coarse full search, or refinement around the best so far
        if (hasParent)
        {
            int2 pg = min(int2(id.xy) >> 1, gGrid.zw - 1);
            int2 qx = int2(clamp(pg.x + ((id.x & 1u) != 0u ? 1 : -1), 0, gGrid.z - 1), pg.y);
            int2 qy = int2(pg.x, clamp(pg.y + ((id.y & 1u) != 0u ? 1 : -1), 0, gGrid.w - 1));
            float2 p0 = gParent.Load(int3(pg, 0)).xy * 2.0;
            float2 p1 = gParent.Load(int3(qx, 0)).xy * 2.0;
            float2 p2 = gParent.Load(int3(qy, 0)).xy * 2.0;
            pred = p0;
            cands[0] = int2(round(p0));
            cands[1] = int2(round(p1));
            cands[2] = int2(round(p2));
            nFirst = 4;
            if (gMotionF.w > 0.5)
            {
                // Temporal predictor: previous pair's flow at this block (finest level only).
                float2 tp = gTemporal.Load(int3(min(int2(id.xy), gGrid.xy - 1), 0)).xy;
                cands[4] = int2(floor(tp + 0.5));
                nFirst = 5;
            }
            rr = gMotion.w;
        }
        const int side = 2 * rr + 1;
        const int total = nFirst + side * side;
        int2 center = int2(0, 0);
        [loop] for (int k = 0; k < total; ++k)
        {
            int2 v;
            if (k < nFirst)
            {
                v = cands[k];
            }
            else
            {
                const int j = k - nFirst;
                if (hasParent && j == 0) center = best;
                const int2 d = int2(j % side - rr, j / side - rr);
                if (hasParent && d.x == 0 && d.y == 0) continue;
                v = center + d;
            }
            float c = Cost(o, v, pred);
            if (c < bestCost) { bestCost = c; best = v; }
        }
        if (hasParent)
        {
            // Still a poor match (not on the finest level, see CPU reference) -> queue for the rescue search.
            float sad = bestCost - gMotionF.x * (abs((float)best.x - pred.x) + abs((float)best.y - pred.y));
            rescue = (int)gMotion2.y > 0 && gMotionF.y < 0.5 && sad > gMotion2.x;
        }
    }

    if (gMotion2.z > 0.5 && valid && gMotion.y != 0 && gMotionF.y < 0.5 && (int)gMotion2.y > 0)
    {
        uint previous;
        gStats.InterlockedAdd(12, 1u, previous);
        if (rescue) gStats.InterlockedAdd(8, 1u, previous);
    }
    if (rescue)
    {
        InterlockedAdd(gsCount, 1u, slot);
        gsJob[slot] = int4(o, best);
        gsPred[slot] = pred;
    }
    GroupMemoryBarrierWithGroupSync();
    uint n = gsCount;
    int  R2 = (int)gMotion2.y;
    int  side = 2 * R2 + 1;
    uint total = (uint)(side * side);
    [loop] for (uint k = 0; k < n; ++k)
    {
        int4   job = gsJob[k];
        float2 jp = gsPred[k];
        gsBlk[gi] = LA(job.xy + int2(gi % BS, gi / BS));
        if (gi == 0) { gsMinCost = 0x7F7FFFFFu; gsMinIdx = 0xFFFFFFFFu; }
        GroupMemoryBarrierWithGroupSync();
        float myBest = 3.0e38;
        uint  myIdx = 0xFFFFFFFFu;
        [loop] for (uint j = gi; j < total; j += 64u)
        {
            int2 v = job.zw + int2((int)(j % (uint)side) - R2, (int)(j / (uint)side) - R2);
            float c = SADShared(job.xy, v) + gMotionF.x * (abs((float)v.x - jp.x) + abs((float)v.y - jp.y));
            if (c < myBest) { myBest = c; myIdx = j; }
        }
        // Lowest cost, ties -> lowest scan index (= the CPU reference's row-major scan with strict <).
        InterlockedMin(gsMinCost, asuint(myBest));
        GroupMemoryBarrierWithGroupSync();
        if (asuint(myBest) == gsMinCost) InterlockedMin(gsMinIdx, myIdx);
        GroupMemoryBarrierWithGroupSync();
        if (rescue && slot == k)
        {
            float mc = asfloat(gsMinCost);
            if (mc < bestCost)
            {
                bestCost = mc;
                best = job.zw + int2((int)(gsMinIdx % (uint)side) - R2, (int)(gsMinIdx / (uint)side) - R2);
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (valid) gOut[id.xy] = float4(float2(best), bestCost, 0.0);
}

// Pass 2: propagation - adopt a 4-neighbour vector if it matches this block better,
// then sub-pixel refinement on the finest level.
#define S2(a, b) { float lo = min(a, b); b = max(a, b); a = lo; }
float Med9(float p[9])
{
    S2(p[1], p[2]); S2(p[4], p[5]); S2(p[7], p[8]);
    S2(p[0], p[1]); S2(p[3], p[4]); S2(p[6], p[7]);
    S2(p[1], p[2]); S2(p[4], p[5]); S2(p[7], p[8]);
    S2(p[0], p[3]); S2(p[5], p[8]); S2(p[4], p[7]);
    S2(p[3], p[6]); S2(p[1], p[4]); S2(p[2], p[5]);
    S2(p[4], p[7]); S2(p[4], p[2]); S2(p[6], p[4]);
    S2(p[4], p[2]);
    return p[4];
}

[numthreads(8, 8, 1)]
void PropagateMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gGrid.x || id.y >= (uint)gGrid.y) return;
    int  bs = gMotion.x;
    int2 o = int2(id.xy) * bs;
    LoadBlockA(o);
    float2 pred = ParentPred(id.xy);
    // Robust smoothness prior (Phase 4): 3x3 median of this level's search results.
    float xs[9], ys[9];
    [unroll] for (int j = 0; j < 9; ++j)
    {
        int2 q = clamp(int2(id.xy) + int2(j % 3 - 1, j / 3 - 1), int2(0, 0), gGrid.xy - 1);
        float2 v = gSearch.Load(int3(q, 0)).xy;
        xs[j] = v.x;
        ys[j] = v.y;
    }
    float2 med = float2(Med9(xs), Med9(ys));
    float  ln = gMotionF.z;
    float4 own = gSearch.Load(int3(id.xy, 0));
    // One loop for the own vector and the 4 neighbours + median (SAD() inlined once, see SearchMain).
    int2  best = int2(own.xy);
    float bestCost = 1e30;
    const int2 nb[4] = { int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
    [loop] for (int i = 0; i < 6; ++i)
    {
        int2 v;
        if (i == 0)
        {
            v = int2(own.xy);
        }
        else if (i < 5)
        {
            int2 q = clamp(int2(id.xy) + nb[i - 1], int2(0, 0), gGrid.xy - 1);
            v = int2(gSearch.Load(int3(q, 0)).xy);
        }
        else
        {
            v = int2(floor(med + 0.5));
        }
        float c = Cost(o, v, pred) + ln * (abs((float)v.x - med.x) + abs((float)v.y - med.y));
        if (c < bestCost) { bestCost = c; best = v; }
    }

    // SAD at the best vector and its 4 neighbours (one loop): [0] centre, then left, right, up, down.
    const bool subPixel = gMotionF.y > 0.5;
    const int2 off5[5] = { int2(0, 0), int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
    float cs[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
    [loop] for (int k = 0; k < (subPixel ? 5 : 1); ++k) cs[k] = SAD(o, best + off5[k]);
    float  c0 = cs[0];
    float2 fv = float2(best);
    if (subPixel)
    {
        // Sub-pixel refinement: parabola through SAD(-1), SAD(0), SAD(+1).
        float cl = cs[1], cr = cs[2], cu = cs[3], cd = cs[4];
        float dxDen = cl - 2.0 * c0 + cr;
        float dyDen = cu - 2.0 * c0 + cd;
        if (dxDen > 1e-6) fv.x += clamp(0.5 * (cl - cr) / dxDen, -0.5, 0.5);
        if (dyDen > 1e-6) fv.y += clamp(0.5 * (cu - cd) / dyDen, -0.5, 0.5);
    }
    gOut[id.xy] = float4(fv, c0, 0.0);
}
)HLSL";

const char* const kMedian = R"HLSL(
Texture2D<float4>   gIn  : register(t0);
Texture2D<float4>   gPrevFlow : register(t1);  // previous pair's median flow (temporal smoothing)
RWTexture2D<float4> gOut : register(u0);
RWTexture2D<float2> gOutH : register(u1);  // R16G16_FLOAT copy of the vectors for the interpolation pass

#define S2(a, b) { float lo = min(a, b); b = max(a, b); a = lo; }

float Med9(float p[9])
{
    S2(p[1], p[2]); S2(p[4], p[5]); S2(p[7], p[8]);
    S2(p[0], p[1]); S2(p[3], p[4]); S2(p[6], p[7]);
    S2(p[1], p[2]); S2(p[4], p[5]); S2(p[7], p[8]);
    S2(p[0], p[3]); S2(p[5], p[8]); S2(p[4], p[7]);
    S2(p[3], p[6]); S2(p[1], p[4]); S2(p[2], p[5]);
    S2(p[4], p[7]); S2(p[4], p[2]); S2(p[6], p[4]);
    S2(p[4], p[2]);
    return p[4];
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gGrid.x || id.y >= (uint)gGrid.y) return;
    float xs[9];
    float ys[9];
    int n = 0;
    [unroll] for (int j = -1; j <= 1; ++j)
    {
        [unroll] for (int i = -1; i <= 1; ++i)
        {
            int2 q = clamp(int2(id.xy) + int2(i, j), int2(0, 0), gGrid.xy - 1);
            float2 v = gIn.Load(int3(q, 0)).xy;
            xs[n] = v.x;
            ys[n] = v.y;
            ++n;
        }
    }
    float cost = gIn.Load(int3(id.xy, 0)).z;
    float2 mv = float2(Med9(xs), Med9(ys));
    // Temporal flow smoothing (Phase 9): gMotionF.w = previous pair valid, gMotion2.z/w = blend / radius.
    if (gMotionF.w > 0.5 && gMotion2.z > 0.0)
    {
        float2 d = gPrevFlow.Load(int3(id.xy, 0)).xy - mv;
        float  dl = length(d);
        if (dl < gMotion2.w) mv += d * (gMotion2.z * (1.0 - dl / gMotion2.w));
    }
    gOut[id.xy] = float4(mv, cost, 0.0);
    gOutH[id.xy] = mv;
}
)HLSL";

const char* const kConsistency = R"HLSL(
Texture2D<float4>   gFwd   : register(t0);
Texture2D<float4>   gBwd   : register(t1);
RWByteAddressBuffer gStats : register(u0);
RWTexture2D<unorm float> gConf : register(u1);  // Phase 8: per block confidence

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gGrid.x || id.y >= (uint)gGrid.y) return;
    float bs = (float)gMotion.x;
    float4 f = gFwd.Load(int3(id.xy, 0));
    float2 c = (float2(id.xy) + 0.5) * bs + f.xy;
    int2 tb = clamp(int2(floor(c / bs)), int2(0, 0), gGrid.xy - 1);
    float2 b = gBwd.Load(int3(tb, 0)).xy;
    bool bad = length(f.xy + b) > 1.0 + 0.1 * length(f.xy);
    // gMotion2.z/w: fallback cost0 / cost1
    float conf = saturate((gMotion2.w - f.z) / (gMotion2.w - gMotion2.z));
    if (bad) conf *= 0.5;
    gConf[id.xy] = conf;
    uint prev;
    gStats.InterlockedAdd(0, (uint)(saturate(f.z) * 1024.0 + 0.5), prev);
    if (bad) gStats.InterlockedAdd(4, 1u, prev);
}
)HLSL";

const char* const kInterp = R"HLSL(
Texture2D<float4> gColA : register(t0);
Texture2D<float4> gColB : register(t1);
Texture2D<float>  gLumA : register(t2);
Texture2D<float>  gLumB : register(t3);
Texture2D<float2> gFwd  : register(t4);  // R16G16_FLOAT flow (1/4 of the RGBA32F bandwidth)
Texture2D<float2> gBwd  : register(t5);
SamplerState      gLinear : register(s0);
Texture2D<float>  gStatic : register(t6);  // static overlay mask (StaticMain)
Texture2D<float>  gConfT  : register(t7);  // per block confidence (Phase 8)
Texture2D<float4> gCandidate : register(t8);  // profile only: selected vector, static flag
RWTexture2D<float4>       gOut   : register(u0);  // RGBA8 UNORM (SDR) or RGBA16F (HDR)
RWByteAddressBuffer       gStats : register(u1);
RWTexture2D<unorm float>  gStaticOut : register(u2);
RWTexture2D<float4>       gCandidateOut : register(u2);  // profile only; StaticMain and CandidateMain are exclusive
RWByteAddressBuffer       gPrevSel : register(u3);  // float2 per pixel: vector chosen by this frame (written)
ByteAddressBuffer         gSelRead : register(t9);  // ... and by the previous frame (hysteresis, neighbour candidates)

// The 4 grid vectors around p (full-res pixels) and the bilinear weights.
void FlowCorners(Texture2D<float2> f, float2 p, out float2 c[4], out float2 fr)
{
    float2 g  = p / gInterp.z - 0.5;
    float2 g0 = floor(g);
    fr = g - g0;
    int2   i0 = int2(g0);
    int2   m  = gGrid.xy - 1;
    float  s  = gInterp.y;
    c[0] = f.Load(int3(clamp(i0,               int2(0, 0), m), 0)) * s;
    c[1] = f.Load(int3(clamp(i0 + int2(1, 0), int2(0, 0), m), 0)) * s;
    c[2] = f.Load(int3(clamp(i0 + int2(0, 1), int2(0, 0), m), 0)) * s;
    c[3] = f.Load(int3(clamp(i0 + int2(1, 1), int2(0, 0), m), 0)) * s;
}

float2 Bilerp(float2 c[4], float2 fr)
{
    return lerp(lerp(c[0], c[1], fr.x), lerp(c[2], c[3], fr.x), fr.y);
}

float2 FlowAt(Texture2D<float2> f, float2 p)
{
    float2 c[4];
    float2 fr;
    FlowCorners(f, p, c, fr);
    return Bilerp(c, fr);
}

// Hardware bilinear (clamp sampler): same clamp-to-edge semantics as the CPU reference, one
// instruction instead of 4 loads; weights are quantized by the sampler (tiny CPU/GPU difference).
float LumAt(Texture2D<float> L, float2 p)
{
    return L.SampleLevel(gLinear, (p + 0.5) / float2(gSizes.zw), 0);
}

float4 ColAt(Texture2D<float4> C, float2 p)
{
    return C.SampleLevel(gLinear, (p + 0.5) / float2(gSizes.zw), 0);
}

float Lanczos3(float x)
{
    x = abs(x);
    if (x < 1e-6) return 1.0;
    if (x >= 3.0) return 0.0;
    float px = 3.14159265 * x;
    return 3.0 * sin(px) * sin(px / 3.0) / (px * px);
}

// Lanczos-3 (6x6 taps) with 25 hardware-bilinear fetches: the two middle taps of each axis have positive
// weights and merge into one fetch. Normalized, clamp-to-edge like the CPU reference.
float4 ColLanczos(Texture2D<float4> C, float2 p)
{
    float2 size = float2(gSizes.zw);
    p = clamp(p, float2(0.0, 0.0), size - 1.0);
    float2 i0 = floor(p);
    float2 f = p - i0;
    // Weights of the taps at offsets k = -2..3 from two sincos per axis instead of 12 sin:
    // sin(pi (f - k)) = (-1)^k sin(pi f),  sin(pi (f - k) / 3) = sin(pi f / 3) cos(pi k / 3) - cos(pi f / 3) sin(pi k / 3).
    float2 s1, c1, s3, c3;
    sincos(3.14159265 * f, s1, c1);
    sincos(1.04719755 * f, s3, c3);
    static const float kCos[6] = { -0.5, 0.5, 1.0, 0.5, -0.5, -1.0 };                 // cos(pi k / 3)
    static const float kSin[6] = { -0.8660254, -0.8660254, 0.0, 0.8660254, 0.8660254, 0.0 };  // sin(pi k / 3)
    static const float kSgn[6] = { 1.0, -1.0, 1.0, -1.0, 1.0, -1.0 };                  // (-1)^k
    float2 w[6];
    [unroll] for (int k = 0; k < 6; ++k)
    {
        float2 x  = f - (k - 2);
        float2 px = 3.14159265 * x;
        float2 num = 3.0 * (kSgn[k] * s1) * (s3 * kCos[k] - c3 * kSin[k]);
        float2 lw = num / max(px * px, 1e-12);
        w[k] = float2(abs(x.x) < 1e-6 ? 1.0 : lw.x, abs(x.y) < 1e-6 ? 1.0 : lw.y);
    }
    float2 wsum = w[0] + w[1] + w[2] + w[3] + w[4] + w[5];
    float2 wm = w[2] + w[3];
    // 5 positions / weights per axis: -2, -1, merged(0,1), +2, +3
    float2 pos[5] = { i0 - 2.0, i0 - 1.0, i0 + w[3] / wm, i0 + 2.0, i0 + 3.0 };
    float2 ww[5] = { w[0], w[1], wm, w[4], w[5] };
    float4 r = 0;
    [unroll] for (int y = 0; y < 5; ++y)
        [unroll] for (int x = 0; x < 5; ++x)
            r += C.SampleLevel(gLinear, (float2(pos[x].x, pos[y].y) + 0.5) / size, 0) * (ww[x].x * ww[y].y);
    return r / (wsum.x * wsum.y);
}

// ---------------------------------------------------------------------------------------------------------
// Shared bodies of main() (production), CandidateMain + SampleMain (profile split). --compare-stages checks
// that both paths produce the same bytes.

// Scene cut: the previous selection belongs to unrelated content (1e6 = "none", as kNoSelection on the CPU).
void ForgetSelection(uint2 id)
{
    gPrevSel.Store2((id.y * (uint)gSizes.z + id.x) * 8, asuint(float2(1e6, 1e6)));
}

bool SceneCut()
{
    if (gScene.x < 0.5) return false;
    float total    = max(1.0, (float)(gGrid.x * gGrid.y));
    float meanCost = (float)gStats.Load(0) / 1024.0 / total;
    float frac     = (float)gStats.Load(4) / total;
    return meanCost > gScene.w || frac > gMotionF.z || (meanCost > gScene.y && frac > gScene.z);
}

// Candidate selection (bidirectional matching). A groupshared luma tile was tried for the candidate errors and
// was ~33 % slower than the texture path on RTX 3080 Ti (the texture cache already serves this pattern).
float2 SelectVector(float2 p, float t, float t1, uint2 id, out bool isStatic)
{
    float2 fc[4], bc[4], ffr, bfr;
    FlowCorners(gFwd, p, fc, ffr);
    FlowCorners(gBwd, p, bc, bfr);
    float2 F  = Bilerp(fc, ffr);
    float2 Bk = Bilerp(bc, bfr);
    // Candidates: smooth (bilinear) vectors, fixed-point re-samples, zero, and the pure
    // corner vectors (keeps foreground / background vectors separate at object edges).
    float2 cands[13];
    cands[0] = F;
    cands[1] = -Bk;
    cands[2] = FlowAt(gFwd, p - F * t);
    cands[3] = -FlowAt(gBwd, p - Bk * t1);
    cands[4] = float2(0.0, 0.0);
    float cornerDev = 0.0;
    [unroll] for (int k = 0; k < 4; ++k)
    {
        cands[5 + k] = fc[k];
        cands[9 + k] = -bc[k];
        cornerDev = max(cornerDev, max(length(fc[k] - F), length(bc[k] - Bk)));
    }
    // Candidate pruning (same threshold as the CPU reference): corners only matter at motion edges.
    // gMotion.y = Performance preset (light): only F, -Bk and zero (cands[2] replaced by zero).
    int numCands = cornerDev > 0.75 ? 13 : 5;
    if (gMotion.y != 0) { cands[2] = float2(0.0, 0.0); numCands = 3; }

    const float2 st[5] = { float2(0, 0), float2(2, 0), float2(-2, 0), float2(0, 2), float2(0, -2) };
    // Temporal hysteresis (same constants as the CPU reference): the vector this pixel used in the
    // previous generated frame gets a small bonus, so near-ties do not switch from frame to frame.
    const uint selAddr = (id.y * (uint)gSizes.z + id.x) * 8;
    const float2 prevV = asfloat(gSelRead.Load2(selAddr));
    float2 v = cands[0];
    float bestErr = 1e30;
    [loop] for (int i = 0; i < numCands; ++i)
    {
        float2 pa = p - cands[i] * t;
        float2 pb = p + cands[i] * t1;
        float e = 0.0;
        [unroll] for (int k = 0; k < 5; ++k)
            e += abs(LumAt(gLumA, pa + st[k]) - LumAt(gLumB, pb + st[k]));
        if (length(cands[i] - prevV) < 0.5) e -= 0.05;
        if (e < bestErr) { bestErr = e; v = cands[i]; }
    }
    // Neighbour candidates at motion edges (same as the CPU reference): the previous frame's choices 2 px away.
    if (numCands == 13)
    {
        const int2 off[4] = { int2(2, 0), int2(-2, 0), int2(0, 2), int2(0, -2) };
        const int2 hiPx = int2(gSizes.zw) - 1;
        [unroll] for (int j = 0; j < 4; ++j)
        {
            const int2 q = clamp(int2(id) + off[j], int2(0, 0), hiPx);
            const float2 cv = asfloat(gSelRead.Load2((uint)(q.y * gSizes.z + q.x) * 8));
            if (cv.x > 5e5) continue;
            float2 qa = p - cv * t;
            float2 qb = p + cv * t1;
            float e = 0.03;  // must win by a margin
            [unroll] for (int k = 0; k < 5; ++k)
                e += abs(LumAt(gLumA, qa + st[k]) - LumAt(gLumB, qb + st[k]));
            if (length(cv - prevV) < 0.5) e -= 0.05;
            if (e < bestErr) { bestErr = e; v = cv; }
        }
    }
    // Edge refinement (same as the CPU reference): at a motion edge try the chosen vector moved by
    // half a pixel in 8 directions; a refinement must win by 0.04.
    if (numCands == 13)
    {
        const float2 rf[8] = { float2(0.5, 0), float2(-0.5, 0), float2(0, 0.5), float2(0, -0.5),
                               float2(0.5, 0.5), float2(-0.5, 0.5), float2(0.5, -0.5), float2(-0.5, -0.5) };
        const float2 base = v;
        [loop] for (int j = 0; j < 8; ++j)
        {
            float2 cv = base + rf[j];
            float2 qa = p - cv * t;
            float2 qb = p + cv * t1;
            float e = 0.04;
            [unroll] for (int k = 0; k < 5; ++k)
                e += abs(LumAt(gLumA, qa + st[k]) - LumAt(gLumB, qb + st[k]));
            if (length(cv - prevV) < 0.5) e -= 0.05;
            if (e < bestErr) { bestErr = e; v = cv; }
        }
    }
    // Static overlay pixel (Phase 7): keep it in place.
    isStatic = gStatic.Load(int3(id, 0)) > 0.5;
    if (isStatic) v = float2(0.0, 0.0);
    gPrevSel.Store2(selAddr, asuint(v));
    return v;
}

// Colour of the generated pixel for the selected vector.
float4 ShadeColor(float2 p, float2 v, bool isStatic, float t, float t1, uint2 id)
{
    float2 pa = p - v * t;
    float2 pb = p + v * t1;
    float cA = length(FlowAt(gFwd, pa) - v);
    float cB = length(-FlowAt(gBwd, pb) - v);
    float invTau2 = 1.0 / (gInterp.w * gInterp.w);
    float wA = t1 / (1.0 + cA * cA * invTau2);
    float wB = t  / (1.0 + cB * cB * invTau2);
    // Disocclusion at the frame border (Phase 6): a side sampled outside its frame is unknown.
    {
        float2 hi = float2(gSizes.zw) - 0.5;
        bool outA = any(pa < -0.5) || any(pa > hi);
        bool outB = any(pb < -0.5) || any(pb > hi);
        if (outA && !outB) { wA = 0.0; wB = max(wB, 1e-3); }
        if (outB && !outA) { wB = 0.0; wA = max(wA, 1e-3); }
    }
    if (isStatic)
    {
        wA = t1;
        wB = t;
    }
    else if (length(v) > 0.5)
    {
        // A moving sample must not come from a static overlay pixel of its frame (HUD smear).
        int2 hiI = gSizes.zw - 1;
        bool sA = gStatic.Load(int3(clamp(int2(pa + 0.5), int2(0, 0), hiI), 0)) > 0.5;
        bool sB = gStatic.Load(int3(clamp(int2(pb + 0.5), int2(0, 0), hiI), 0)) > 0.5;
        if (sA && !sB) { wA = 0.0; wB = max(wB, 1e-3); }
        if (sB && !sA) { wB = 0.0; wA = max(wA, 1e-3); }
    }
    if (t > 1.0)
    {
        // Extrapolation (Phase 14): the newest frame is the source, A only where B's sample is outside.
        if (wB > 0.0 || wA <= 0.0) { wA = 0.0; wB = 1.0; } else { wA = 1.0; wB = 0.0; }
    }
    if (wA + wB < 1e-3) { wA = t1; wB = t; }
    // Performance preset: bilinear; otherwise Lanczos-3 (keeps thin lines sharp).
    float4 ca = gMotion.y != 0 ? ColAt(gColA, pa) : ColLanczos(gColA, pa);
    float4 cb = gMotion.y != 0 ? ColAt(gColB, pb) : ColLanczos(gColB, pb);
    float4 col = (ca * wA + cb * wB) / (wA + wB);
    // Low-confidence fallback (Phase 8): move towards the nearest real frame. gMotion2.x = strength.
    if (gMotion2.x > 0.0 && !isStatic)
    {
        float2 g  = p / gInterp.z - 0.5;
        float2 g0 = floor(g);
        float2 fr = g - g0;
        int2 i0 = int2(g0);
        int2 hiG = gGrid.xy - 1;
        float c00 = gConfT.Load(int3(clamp(i0, int2(0, 0), hiG), 0));
        float c10 = gConfT.Load(int3(clamp(i0 + int2(1, 0), int2(0, 0), hiG), 0));
        float c01 = gConfT.Load(int3(clamp(i0 + int2(0, 1), int2(0, 0), hiG), 0));
        float c11 = gConfT.Load(int3(clamp(i0 + int2(1, 1), int2(0, 0), hiG), 0));
        float top = c00 + (c10 - c00) * fr.x;
        float bot = c01 + (c11 - c01) * fr.x;
        float fbw = (1.0 - (top + (bot - top) * fr.y)) * gMotion2.x;
        float4 nearC = t < 0.5 ? gColA.Load(int3(id, 0)) : gColB.Load(int3(id, 0));
        col += (nearC - col) * fbw;
    }
    if (gMotion2.y > 0.5) col = max(col, 0.0);  // HDR: Lanczos lobes must not create negative light
    return col;
}

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gSizes.z || id.y >= (uint)gSizes.w) return;
    float t  = gInterp.x;
    float t1 = 1.0 - t;
    if (SceneCut())
    {
        // Scene cut: never blend two unrelated images; show the nearest real frame.
        gOut[id.xy] = (t < 0.5) ? gColA.Load(int3(id.xy, 0)) : gColB.Load(int3(id.xy, 0));
        ForgetSelection(id.xy);
        return;
    }
    float2 p = float2(id.xy);
    bool isStatic;
    float2 v = SelectVector(p, t, t1, id.xy, isStatic);
    gOut[id.xy] = ShadeColor(p, v, isStatic, t, t1, id.xy);
}

// Profile-only split of main(): candidate selection writes an unquantized RGBA32F intermediate,
// then sampling reads it.
[numthreads(16, 16, 1)]
void CandidateMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gSizes.z || id.y >= (uint)gSizes.w) return;
    float t  = gInterp.x;
    float t1 = 1.0 - t;
    if (SceneCut())
    {
        gCandidateOut[id.xy] = float4(0.0, 0.0, 0.0, 0.0);
        ForgetSelection(id.xy);
        return;
    }
    bool isStatic;
    float2 v = SelectVector(float2(id.xy), t, t1, id.xy, isStatic);
    gCandidateOut[id.xy] = float4(v, isStatic ? 1.0 : 0.0, 0.0);
}

[numthreads(16, 16, 1)]
void SampleMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gSizes.z || id.y >= (uint)gSizes.w) return;
    float t  = gInterp.x;
    float t1 = 1.0 - t;
    // Repeat the cut decision here: CandidateMain intentionally has no colour output binding.
    if (SceneCut())
    {
        gOut[id.xy] = (t < 0.5) ? gColA.Load(int3(id.xy, 0)) : gColB.Load(int3(id.xy, 0));
        return;
    }
    float4 selected = gCandidate.Load(int3(id.xy, 0));
    gOut[id.xy] = ShadeColor(float2(id.xy), selected.xy, selected.z > 0.5, t, t1, id.xy);
}

// Static overlay mask (Phase 7), mirrors CpuInterpolator::staticMask.
[numthreads(16, 16, 1)]
void StaticMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gSizes.z || id.y >= (uint)gSizes.w) return;
    int2   q = int2(id.xy);
    float2 p = float2(q);
    float  st = 0.0;
    float2 uv = (p + 0.5) / float2(gSizes.zw);
    [unroll] for (int k = 0; k < 4; ++k)
        if (k < (int)gHud.w && all(uv >= gHudRect[k].xy) && all(uv < gHudRect[k].zw)) st = 1.0;
    if (st == 0.0 && gHud.x > 0.0)
    {
        int2 hiI = gSizes.zw - 1;
        bool self = abs(gLumA.Load(int3(q, 0)) - gLumB.Load(int3(q, 0))) < gHud.x;
        float2 f = FlowAt(gFwd, p);
        if (self && length(f) > 1.0)
        {
            int   cnt = 0;
            float s0 = 0.0, sf = 0.0;
            [unroll] for (int j = -1; j <= 1; ++j)
            {
                [unroll] for (int i = -1; i <= 1; ++i)
                {
                    int2  r = clamp(q + int2(i, j), int2(0, 0), hiI);
                    float a = gLumA.Load(int3(r, 0));
                    float d0 = abs(a - gLumB.Load(int3(r, 0)));
                    cnt += d0 < gHud.x ? 1 : 0;
                    s0 += d0;
                    sf += abs(a - LumAt(gLumB, p + float2(i, j) + f));
                }
            }
            st = (cnt >= (int)gHud.y && s0 < gHud.z * sf) ? 1.0 : 0.0;
        }
    }
    gStaticOut[id.xy] = st;
}
)HLSL";

// Neural refinement (Phase 16, experimental). Weights in a Buffer<float> (layout of src/nn/refine.hpp).
const char* const kNeural = R"HLSL(
// Weights in a constant buffer (fully unrolled loops -> immediate constant reads, no per-MAC buffer loads).
cbuffer NN : register(b1) { float4 gNW[921]; };  // 3683 floats, layout of src/nn/refine.hpp
#define W(i) gNW[(i) >> 2][(i) & 3]
Texture2D<float4>   gInt   : register(t1);  // interpolated frame
Texture2D<float4>   gColA  : register(t2);
Texture2D<float4>   gColB  : register(t3);
Texture2D<float4>   gH0    : register(t4);  // hidden layer 1 (4 x 4 channels)
Texture2D<float4>   gH1    : register(t5);
Texture2D<float4>   gH2    : register(t6);
Texture2D<float4>   gH3    : register(t7);
RWTexture2D<float4> gO0    : register(u0);
RWTexture2D<float4> gO1    : register(u1);
RWTexture2D<float4> gO2    : register(u2);
RWTexture2D<float4> gO3    : register(u3);
RWByteAddressBuffer gStats : register(u4);  // scene statistics (OutputMain: no refinement on a scene cut)

#define OFF_W1 0
#define OFF_B1 1296
#define OFF_W2 1312
#define OFF_B2 3616
#define OFF_W3 3632
#define OFF_B3 3680

int2 Cl(int2 p) { return clamp(p, int2(0, 0), gSizes.xy - 1); }

[numthreads(8, 8, 1)]
void HiddenMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gSizes.x || id.y >= (uint)gSizes.y) return;
    float in9[9][9];  // [channel][tap]
    [unroll] for (int t = 0; t < 9; ++t)
    {
        int2 q = Cl(int2(id.xy) + int2(t % 3 - 1, t / 3 - 1));
        float3 a = gInt.Load(int3(q, 0)).rgb, b = gColA.Load(int3(q, 0)).rgb, c = gColB.Load(int3(q, 0)).rgb;
        in9[0][t] = a.r; in9[1][t] = a.g; in9[2][t] = a.b;
        in9[3][t] = b.r; in9[4][t] = b.g; in9[5][t] = b.b;
        in9[6][t] = c.r; in9[7][t] = c.g; in9[8][t] = c.b;
    }
    float h[16];
    [unroll] for (int oc = 0; oc < 16; ++oc)
    {
        float s = W(OFF_B1 + oc);
        [unroll] for (int ic = 0; ic < 9; ++ic)
            [unroll] for (int t2 = 0; t2 < 9; ++t2) s += W(OFF_W1 + (oc * 9 + ic) * 9 + t2) * in9[ic][t2];
        h[oc] = max(s, 0.0);
    }
    gO0[id.xy] = float4(h[0], h[1], h[2], h[3]);
    gO1[id.xy] = float4(h[4], h[5], h[6], h[7]);
    gO2[id.xy] = float4(h[8], h[9], h[10], h[11]);
    gO3[id.xy] = float4(h[12], h[13], h[14], h[15]);
}

[numthreads(8, 8, 1)]
void OutputMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)gSizes.x || id.y >= (uint)gSizes.y) return;
    float hin[16][9];
    [unroll] for (int t = 0; t < 9; ++t)
    {
        int3 q = int3(Cl(int2(id.xy) + int2(t % 3 - 1, t / 3 - 1)), 0);
        float4 v0 = gH0.Load(q), v1 = gH1.Load(q), v2 = gH2.Load(q), v3 = gH3.Load(q);
        hin[0][t] = v0.x; hin[1][t] = v0.y; hin[2][t] = v0.z; hin[3][t] = v0.w;
        hin[4][t] = v1.x; hin[5][t] = v1.y; hin[6][t] = v1.z; hin[7][t] = v1.w;
        hin[8][t] = v2.x; hin[9][t] = v2.y; hin[10][t] = v2.z; hin[11][t] = v2.w;
        hin[12][t] = v3.x; hin[13][t] = v3.y; hin[14][t] = v3.z; hin[15][t] = v3.w;
    }
    float3 r = float3(W(OFF_B3 + 0), W(OFF_B3 + 1), W(OFF_B3 + 2));
    [unroll] for (int oc = 0; oc < 16; ++oc)
    {
        float s = W(OFF_B2 + oc);
        [unroll] for (int ic = 0; ic < 16; ++ic)
            [unroll] for (int t2 = 0; t2 < 9; ++t2) s += W(OFF_W2 + (oc * 16 + ic) * 9 + t2) * hin[ic][t2];
        s = max(s, 0.0);
        r += float3(W(OFF_W3 + 0 * 16 + oc), W(OFF_W3 + 1 * 16 + oc), W(OFF_W3 + 2 * 16 + oc)) * s;
    }
    float4 c = gInt.Load(int3(id.xy, 0));
    // Scene cut: the interpolated frame is the nearest real frame, keep it untouched (as the CPU reference).
    if (gScene.x > 0.5)
    {
        float total    = max(1.0, (float)(gGrid.x * gGrid.y));
        float meanCost = (float)gStats.Load(0) / 1024.0 / total;
        float frac     = (float)gStats.Load(4) / total;
        if (meanCost > gScene.w || frac > gMotionF.z || (meanCost > gScene.y && frac > gScene.z)) r = 0.0;
    }
    gO0[id.xy] = float4(saturate(c.rgb + r), c.a);
}
)HLSL";

// Timing fence: one thread reads one texel of a pass's output. A dispatch that reads what the previous pass
// wrote cannot start before that pass finished, so a timestamp issued right after it marks the real end.
const char* const kFence = R"HLSL(
Texture2D<float4>   gAny  : register(t0);
RWByteAddressBuffer gSink : register(u0);
[numthreads(1, 1, 1)]
void main()
{
    gSink.Store(0, asuint(gAny.Load(int3(0, 0, 0)).x));
}
)HLSL";

}  // namespace gfg::d3d11shaders
