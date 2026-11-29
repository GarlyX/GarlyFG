#include "d3d11/game3d_gpu.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace gfg {

namespace {

constexpr int kMaxPrims = 256;
constexpr int kMaxWalkers = 8;

// Port of Game3D::shade() (game3d.cpp) and the game3d HUD of SyntheticScene::render() (synthetic_scene.cpp).
const char* const kShader = R"HLSL(
struct Prim { float3 lo; int kind; float3 hi; int material; uint seed; int walker; uint2 pad; };
StructuredBuffer<Prim> gPrims : register(t0);
Texture2D<float4> gOverlay : register(t1);  // UI layer, premultiplied alpha
RWTexture2D<unorm float4> gOut : register(u0);
cbuffer Frame : register(b0)
{
    float3 gPos;   float gSeconds;
    float3 gFwd;   float gTanX;
    float3 gRight; float gTanY;
    float3 gUp;    uint gPrimCount;
    float3 gSun;   uint gSeed;
    uint2 gSize;   uint gAA; uint gFlags;   // flags: 1 classic HUD, 2 white frame, 4 white patch, 8 UI layer
    float4 gWalker[8];
    float4 gFx[4];  // [0]: damage vignette, effects on, muzzle flash, night; [1]: flashlight direction, on;
                    // [2]: motion blur shutter (share of the frame), film grain, vignette, chromatic aberration;
                    // [3].x: frame counter
    float4 gPrev[4];  // previous frame's camera: position, forward, right, up (motion blur)
};
Texture2D<float4> gScene : register(t2);  // post pass: the toned scene of the first pass

// The camera of the current sample: the frame's camera, or with motion blur one between the previous and this one.
static float3 vPos, vFwd, vRight, vUp;

#define MAX_PRIMS 256
groupshared Prim sP[MAX_PRIMS];

uint hash3(int x, int y, uint seed)
{
    uint h = (uint(x) * 0x8da6b343u) ^ (uint(y) * 0xd8163841u) ^ (seed * 0xcb1ab31fu);
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}
float hashF(int x, int y, uint seed) { return float(hash3(x, y, seed) & 0xFFFFFFu) * (1.0 / 16777215.0); }
float smooth1(float t) { return t * t * (3.0 - 2.0 * t); }
float fract1(float x) { return x - floor(x); }
float noise(float x, float y, uint seed)
{
    float fx0 = floor(x), fy0 = floor(y);
    int ix = int(fx0), iy = int(fy0);
    float fx = smooth1(x - fx0), fy = smooth1(y - fy0);
    float a = hashF(ix, iy, seed), b = hashF(ix + 1, iy, seed);
    float c = hashF(ix, iy + 1, seed), d = hashF(ix + 1, iy + 1, seed);
    float ab = a + (b - a) * fx, cd = c + (d - c) * fx;
    return ab + (cd - ab) * fy;
}
float3 walkerOff(int w) { return w >= 0 ? gWalker[w].xyz : float3(0, 0, 0); }

bool intersectPrim(uint i, float3 o, float3 d, float3 inv, float tMax, out float t, out float3 n)
{
    Prim p = sP[i];
    float3 off = walkerOff(p.walker);
    t = 0;
    n = float3(0, 0, 0);
    if (p.kind == 0)
    {
        float3 lo = p.lo + off, hi = p.hi + off;
        float3 t1 = (lo - o) * inv, t2 = (hi - o) * inv;
        float3 a = min(t1, t2), b = max(t1, t2);
        float tmin = max(a.x, max(a.y, a.z));
        float tmax = min(b.x, min(b.y, b.z));
        if (tmax < tmin || tmin < 1e-4 || tmin >= tMax) return false;
        t = tmin;
        if (tmin == a.x) n = float3(d.x > 0 ? -1.0 : 1.0, 0, 0);
        else if (tmin == a.y) n = float3(0, d.y > 0 ? -1.0 : 1.0, 0);
        else n = float3(0, 0, d.z > 0 ? -1.0 : 1.0);
        return true;
    }
    float3 c = p.lo + off;
    float r = p.hi.x;
    float3 oc = o - c;
    float bb = dot(oc, d);
    float h = bb * bb - (dot(oc, oc) - r * r);
    if (h < 0) return false;
    float tt = -bb - sqrt(h);
    if (tt < 1e-4 || tt >= tMax) return false;
    t = tt;
    n = (o + d * tt - c) * (1.0 / r);
    return true;
}

bool shadowed(float3 p)
{
    float3 d = gSun;
    float3 inv = float3(1.0 / (abs(d.x) > 1e-6 ? d.x : 1e-6), 1.0 / d.y, 1.0 / (abs(d.z) > 1e-6 ? d.z : 1e-6));
    float t;
    float3 n;
    for (uint i = 0; i < gPrimCount; ++i)
        if (intersectPrim(i, p, d, inv, 1e30, t, n)) return true;
    return false;
}

// Night (gFx[0].w): a dark sky with stars fixed to directions (a few twinkle) and the moon (gSun holds its
// direction at night, so the moon casts the shadows); clouds hide the stars.
float3 nightSky(float3 d)
{
    float up = sqrt(max(d.y, 0.0));
    float3 c = lerp(float3(0.025, 0.03, 0.05), float3(0.004, 0.006, 0.016), up);
    if (d.y > 0.0)
    {
        float2 g = float2(atan2(d.x, d.z), asin(saturate(d.y))) * (180.0 / 3.14159265);
        float h = hashF(int(floor(g.x)), int(floor(g.y)), gSeed + 50);
        if (h > 0.985)
        {
            float2 f = frac(g) - 0.5;
            float tw = 0.7 + 0.3 * sin(gSeconds * (3.0 + h * 40.0) + h * 100.0);
            c += (h - 0.985) / 0.015 * 0.9 * tw * exp(-dot(f, f) * 40.0);
        }
        float u = d.x / max(d.y, 0.02) * 0.6 + 0.02 * gSeconds, v = d.z / max(d.y, 0.02) * 0.6;
        float cl = 0.65 * noise(u, v, gSeed + 11) + 0.35 * noise(u * 3.1, v * 3.1, gSeed + 12);
        float cover = smooth1(clamp((cl - 0.55) / 0.25, 0.0, 1.0)) * min(1.0, d.y * 4.0);
        c = lerp(c, float3(0.05, 0.055, 0.07), cover);
    }
    float m = max(0.0, dot(d, gSun));
    c += (m > 0.9993 ? float3(1.6, 1.6, 1.5) : float3(0, 0, 0)) + pow(m, 64.0) * float3(0.05, 0.06, 0.09);
    return c;
}

float3 sky(float3 d)
{
    if (gFx[0].w > 0.5) return nightSky(d);
    float up = sqrt(max(d.y, 0.0));
    float3 c = float3(lerp(0.62, 0.16, up), lerp(0.70, 0.34, up), lerp(0.80, 0.72, up));
    if (d.y > 0.02)
    {
        float u = d.x / d.y * 0.6 + 0.02 * gSeconds, v = d.z / d.y * 0.6;
        float cl = 0.65 * noise(u, v, gSeed + 11) + 0.35 * noise(u * 3.1, v * 3.1, gSeed + 12);
        float cover = smooth1(clamp((cl - 0.55) / 0.25, 0.0, 1.0)) * min(1.0, d.y * 4.0);
        c = lerp(c, float3(0.95, 0.95, 0.97), cover);
    }
    float s = max(0.0, dot(d, gSun));
    float s2 = s * s, s4 = s2 * s2, s8 = s4 * s4;
    float glow = (s > 0.97 ? exp(300.0 * log(s)) * 2.0 : 0.0) + s8 * s4 * 0.15;
    return c + glow * float3(1.0, 0.92, 0.75);
}

float3 material(int prim, float3 pw, float3 n, out bool glass)
{
    glass = false;
    if (prim < 0)
    {
        float tx = pw.x * 0.5, tz = pw.z * 0.5;
        int ix = int(floor(tx)), iz = int(floor(tz));
        float mx = min(fract1(tx), 1 - fract1(tx)), mz = min(fract1(tz), 1 - fract1(tz));
        float tileVar = hashF(ix, iz, gSeed + 1);
        float detail = noise(pw.x * 3.0, pw.z * 3.0, gSeed + 2);
        float k = (0.24 + 0.14 * tileVar) * (0.75 + 0.5 * detail);
        if (min(mx, mz) < 0.03) k *= 0.45;
        float3 c = float3(k * 1.02, k * 0.98, k * 0.9);
        float grass = smooth1(clamp((noise(pw.x * 0.09, pw.z * 0.09, gSeed + 3) - 0.55) / 0.15, 0.0, 1.0));
        if (grass > 0)
        {
            float blades = noise(pw.x * 14.0, pw.z * 14.0, gSeed + 4);
            c = lerp(c, float3(0.18 + 0.10 * blades, 0.36 + 0.22 * blades, 0.10 + 0.05 * blades), grass);
        }
        return c;
    }
    Prim p = sP[prim];
    float3 q = pw - walkerOff(p.walker);
    float u, v;
    if (abs(n.x) > 0.5) { u = q.z; v = q.y; }
    else if (abs(n.y) > 0.5) { u = q.x; v = q.z; }
    else { u = q.x; v = q.y; }
    switch (p.material)
    {
    case 1:
    {
        float wu = fract1(u / 3.0), wv = fract1(v / 3.5);
        if (abs(n.y) < 0.5 && v > 1.5 && wu > 0.3 && wu < 0.7 && wv > 0.3 && wv < 0.78)
        {
            bool frame = wu < 0.33 || wu > 0.67 || wv < 0.34 || wv > 0.74 || abs(wu - 0.5) < 0.012;
            glass = !frame;
            return frame ? float3(0.75, 0.72, 0.66) : float3(0.07, 0.09, 0.13);
        }
        float row = floor(v / 0.22);
        float bu = u / 0.5 + ((int(row) & 1) != 0 ? 0.5 : 0.0);
        float mortarU = min(fract1(bu), 1 - fract1(bu)) * 0.5;
        float mortarV = min(fract1(v / 0.22), 1 - fract1(v / 0.22)) * 0.22;
        float bv = hashF(int(floor(bu)), int(row), p.seed);
        if (min(mortarU, mortarV) < 0.012) return float3(0.62, 0.60, 0.56);
        return float3(0.52 + 0.18 * bv, 0.26 + 0.08 * bv, 0.18 + 0.05 * bv);
    }
    case 2:
    {
        float k = 0.5 + 0.15 * noise(u * 2.0, v * 2.0, p.seed) + 0.08 * noise(u * 0.7, v * 6.0, p.seed + 1);
        return float3(k, k, k * 1.03);
    }
    case 3:
    {
        float pu = fract1(u), pv = fract1(v);
        bool frame = pu < 0.08 || pu > 0.92 || pv < 0.08 || pv > 0.92;
        float plank = hashF(int(floor(v / 0.2)), int(floor(u)), p.seed);
        float grain = noise(u * 1.5, v * 18.0, p.seed + 2);
        float k = (0.55 + 0.2 * plank) * (0.85 + 0.3 * grain);
        if (frame) k *= 0.6;
        return float3(k * 0.78, k * 0.55, k * 0.32);
    }
    case 4: return float3(0.16, 0.16, 0.18);
    case 5:
    {
        float hue = hashF(prim, 3, p.seed);
        float stripe = fract1(q.y / 0.15) < 0.5 ? 1.0 : 0.7;
        return float3((0.25 + 0.5 * hue) * stripe, (0.2 + 0.3 * (1 - hue)) * stripe, (0.55 - 0.3 * hue) * stripe);
    }
    case 6:
    {
        float k = 0.3 + 0.15 * noise(u * 3.0, v * 0.5, p.seed) + 0.1 * noise(u * 20.0, v * 2.0, p.seed + 1);
        return float3(k * 0.9, k * 0.65, k * 0.4);
    }
    case 7:
    {
        float a = atan2(n.z, n.x), e = n.y;
        float l1 = noise(a * 9.0, e * 9.0, p.seed), l2 = noise(a * 31.0, e * 31.0, p.seed + 1);
        float k = 0.55 + 0.45 * (0.5 * l1 + 0.5 * l2);
        return float3(0.14 * k, 0.38 * k, 0.10 * k);
    }
    default: return float3(0.82, 0.62, 0.50);
    }
}

float tone(float c)
{
    float x = clamp(c, 0.0, 4.0) * 1.1;
    x = x / (1.0 + 0.35 * x);
    return pow(min(x, 1.0), 0.4545);
}

)HLSL" R"HLSL(// --- Effects (test game, gFx[0].y): off, the image is the CPU reference's. ---
// A burning barrel (smoke, sparks, a flickering light), an explosion every 11 s that lights the courtyard, puddles
// reflecting the scene with moving ripples, window glass reflecting the sky, specular metal, the weapon's muzzle
// flash. View-dependent reflections and semi-transparent particles move differently from the surfaces behind
// them: motion vectors of the surface are wrong for them.
static const float3 kBarrelLo = float3(6.15, 0.0, -15.85);
static const float3 kBarrelHi = float3(6.85, 0.95, -15.15);
static const float3 kFirePos = float3(6.5, 1.15, -15.5);
static const float3 kBoomPos = float3(-17.0, 1.6, 17.0);
#define SMOKE 24
#define SPARKS 14

float fireFlicker()
{
    float t = gSeconds;
    return 0.78 + 0.14 * sin(t * 13.0) * sin(t * 7.3 + 1.0) + 0.08 * (noise(t * 9.0, 0.5, gSeed + 40) * 2.0 - 1.0);
}
// Explosion every 11 s: x = phase (s), y = radius, z = brightness (0 = none).
float3 boom()
{
    float e = fmod(gSeconds, 11.0);
    if (e > 1.4) return float3(e, 0, 0);
    float k = e < 0.08 ? e / 0.08 : exp(-(e - 0.08) * 3.5);
    return float3(e, 0.3 + 2.8 * smoothstep(0.0, 0.35, e), k);
}

bool hitBox(float3 lo, float3 hi, float3 o, float3 d, float3 inv, float tMax, out float t, out float3 n)
{
    float3 t1 = (lo - o) * inv, t2 = (hi - o) * inv;
    float3 a = min(t1, t2), b = max(t1, t2);
    float tmin = max(a.x, max(a.y, a.z));
    float tmax = min(b.x, min(b.y, b.z));
    t = tmin;
    n = float3(0, 0, 0);
    if (tmax < tmin || tmin < 1e-4 || tmin >= tMax) return false;
    if (tmin == a.x) n = float3(d.x > 0 ? -1.0 : 1.0, 0, 0);
    else if (tmin == a.y) n = float3(0, d.y > 0 ? -1.0 : 1.0, 0);
    else n = float3(0, 0, d.z > 0 ? -1.0 : 1.0);
    return true;
}

// Night: three street lamps (lamp 1 is broken and flickers), a flashlight held at the camera's side.
static const float3 kLamps[3] = {float3(-7.0, 3.4, -2.0), float3(12.0, 3.4, -6.0), float3(3.0, 3.4, 15.0)};
float lampLevel(int k)
{
    return k == 1 ? 0.1 + 0.9 * step(0.3, noise(gSeconds * 7.0, 3.0, gSeed + 70)) : 1.0;
}

// Closest hit: ground (-1), a primitive (>= 0), the fire barrel (-3, effects only), a lamp post (-4) or lamp
// head (-5, night only); -2 nothing.
void traceScene(float3 o, float3 d, float3 inv, bool fx, out float best, out int hitPrim, out float3 hitN)
{
    best = 1e30;
    hitPrim = -2;
    hitN = float3(0, 0, 0);
    if (d.y < -1e-5)
    {
        best = -o.y / d.y;
        hitPrim = -1;
        hitN = float3(0, 1, 0);
    }
    for (uint i = 0; i < gPrimCount; ++i)
    {
        float t;
        float3 n;
        if (intersectPrim(i, o, d, inv, best, t, n))
        {
            best = t;
            hitPrim = int(i);
            hitN = n;
        }
    }
    if (fx)
    {
        float t;
        float3 n;
        if (hitBox(kBarrelLo, kBarrelHi, o, d, inv, best, t, n))
        {
            best = t;
            hitPrim = -3;
            hitN = n;
        }
    }
    if (gFx[0].w > 0.5)
    {
        [loop] for (int k = 0; k < 3; ++k)
        {
            float3 b = float3(kLamps[k].x, 0.0, kLamps[k].z);
            float t;
            float3 n;
            if (hitBox(b - float3(0.07, 0.0, 0.07), b + float3(0.07, 3.5, 0.07), o, d, inv, best, t, n))
            {
                best = t;
                hitPrim = -4;
                hitN = n;
            }
            if (hitBox(b + float3(-0.22, 3.5, -0.22), b + float3(0.22, 3.75, 0.22), o, d, inv, best, t, n))
            {
                best = t;
                hitPrim = -5 - k;  // -5, -6, -7: which lamp
                hitN = n;
            }
        }
    }
}

float3 invDir(float3 d)
{
    return 1.0 / float3(abs(d.x) > 1e-7 ? d.x : 1e-7, abs(d.y) > 1e-7 ? d.y : 1e-7, abs(d.z) > 1e-7 ? d.z : 1e-7);
}

float3 nightLights(float3 p, float3 n)
{
    float3 l = float3(0, 0, 0);
    [loop] for (int k = 0; k < 3; ++k)
    {
        float3 L = kLamps[k] - p;
        float d2 = dot(L, L);
        float dl = sqrt(d2);
        l += float3(1.0, 0.78, 0.45) * lampLevel(k) * 12.0 * max(0.0, dot(n, L / dl)) / (1.0 + d2);
    }
    if (gFx[1].w > 0.5)
    {
        // Flashlight: a cone with rings, following the view a little late (gFx[1].xyz), with shadows.
        float3 o = vPos + vRight * 0.22 - vUp * 0.18;
        float3 L = o - p;
        float d2 = dot(L, L);
        float dl = sqrt(d2);
        float3 Ln = L / dl;
        float cosA = dot(-Ln, gFx[1].xyz);
        float cone = smoothstep(0.86, 0.97, cosA);
        if (cone > 0.0)
        {
            float ring = 0.85 + 0.15 * sin(acos(saturate(cosA)) * 140.0);
            float vis = 1.0;
            float3 inv = invDir(Ln);
            float t;
            float3 nn;
            for (uint i = 0; i < gPrimCount; ++i)
                if (intersectPrim(i, p + n * 0.01, Ln, inv, dl, t, nn))
                {
                    vis = 0.0;
                    break;
                }
            l += float3(1.0, 0.95, 0.85) * 30.0 * cone * ring * vis * max(0.0, dot(n, Ln)) / (1.0 + d2);
        }
    }
    return l;
}

// Lit windows at night (warm, 30 % of them; one in thirty flickers like a television).
float3 windowGlow(int prim, float3 p, float3 n)
{
    float u = abs(n.x) > 0.5 ? p.z : p.x;
    float h = hashF(int(floor(u / 3.0)), int(floor(p.y / 3.5)), sP[prim].seed + 7);
    if (h < 0.7) return float3(0, 0, 0);
    float flick = h > 0.97 ? 0.3 + 0.7 * noise(gSeconds * 9.0, h * 50.0, gSeed + 60) : 1.0;
    return float3(1.0, 0.62, 0.28) * (0.5 + 0.8 * (h - 0.7) / 0.3) * flick;
}

// Lit surface colour (linear, before fog) at a hit; `lit` returns the sun term.
float3 shadeHit(int hitPrim, float3 p, float3 n, float3 d, bool fx, out float lit, out bool glass)
{
    float3 a;
    lit = 0.0;
    if (hitPrim <= -5)  // lamp head: emissive
    {
        glass = false;
        return float3(3.0, 2.4, 1.5) * lampLevel(-5 - hitPrim);
    }
    if (hitPrim == -3 || hitPrim == -4)
    {
        glass = false;
        float k = 0.8 + 0.4 * noise(p.x * 6.0 + p.z * 6.0, p.y * 6.0, gSeed + 30);
        a = (hitPrim == -3 ? float3(0.20, 0.15, 0.12) : float3(0.12, 0.13, 0.14)) * k;
    }
    else
    {
        a = material(hitPrim, p, n, glass);
    }
    float ndl = max(0.0, dot(n, gSun));
    lit = ndl > 0.0 && !shadowed(p + n * 0.01) ? ndl : 0.0;
    float amb = 0.20 + 0.10 * n.y;
    float3 light = amb * float3(0.85, 0.92, 1.10) + 1.15 * lit * float3(1.0, 0.95, 0.85);
    bool night = gFx[0].w > 0.5;
    if (night) light = amb * float3(0.02, 0.025, 0.045) + 1.15 * lit * float3(0.05, 0.065, 0.11) + nightLights(p, n);
    if (!fx)
    {
        float3 cc = a * light;
        if (night && glass) cc += windowGlow(hitPrim, p, n);
        return cc;
    }
    float3 L = kFirePos - p;
    float dl = length(L);
    light += float3(1.0, 0.55, 0.2) * fireFlicker() * 2.2 * max(0.0, dot(n, L / dl)) / (1.0 + dl * dl);
    float3 b = boom();
    if (b.z > 0.0)
    {
        float3 Lb = kBoomPos - p;
        float db = length(Lb);
        light += float3(1.0, 0.7, 0.35) * b.z * (6.0 * max(0.0, dot(n, Lb / db)) / (1.0 + 0.04 * db * db) + 0.35);
    }
    if (gFx[0].z > 0.0)
    {
        float3 mp = vPos + vRight * 0.25 - vUp * 0.15 + vFwd * 0.6;
        float3 Lm = mp - p;
        float dm = length(Lm);
        light += float3(1.0, 0.75, 0.4) * gFx[0].z * 3.0 * max(0.0, dot(n, Lm / dm)) / (1.0 + 0.5 * dm * dm);
    }
    float3 c = a * light;
    bool metal = hitPrim == -3 || hitPrim == -4 || (hitPrim >= 0 && sP[hitPrim].material == 4);
    if (metal) c += 0.9 * pow(max(dot(n, normalize(gSun - d)), 0.0), 60.0) * lit * (night ? float3(0.1, 0.13, 0.22) : float3(1.0, 0.95, 0.85));
    if (glass)
    {
        float3 r = reflect(d, n);
        float f = 0.25 + 0.55 * pow(1.0 - saturate(dot(-d, n)), 3.0);
        c = lerp(c, sky(r), f);
        if (night) c += windowGlow(hitPrim, p, n);
    }
    return c;
}

float3 fogged(float3 c, float dist)
{
    return lerp(c, gFx[0].w > 0.5 ? float3(0.02, 0.025, 0.04) : float3(0.62, 0.70, 0.80), 1.0 - exp(-dist / 240.0));
}

float puddleMask(float3 p)
{
    float grass = noise(p.x * 0.09, p.z * 0.09, gSeed + 3);
    if (grass > 0.5) return 0.0;
    return smooth1(saturate((noise(p.x * 0.21, p.z * 0.21, gSeed + 21) - 0.58) / 0.08));
}

float3 shadeSample(float px, float py)
{
    float nx = (px + 0.5) / gSize.x * 2.0 - 1.0;
    float ny = 1.0 - (py + 0.5) / gSize.y * 2.0;
    float3 d = normalize(vFwd + vRight * (nx * gTanX) + vUp * (ny * gTanY));
    float3 inv = invDir(d);
    bool fx = gFx[0].y > 0.5;
    float best;
    int hitPrim;
    float3 hitN;
    traceScene(vPos, d, inv, fx, best, hitPrim, hitN);
    float3 c;
    if (hitPrim == -2)
    {
        c = sky(d);
    }
    else
    {
        float3 p = vPos + d * best;
        float lit;
        bool glass;
        c = shadeHit(hitPrim, p, hitN, d, fx, lit, glass);
        if (fx && hitPrim == -1)
        {
            float m = puddleMask(p);
            if (m > 0.0)
            {
                // Wet ground: darker, a rippled mirror of the scene (a second ray).
                float t = gSeconds;
                float3 wn = normalize(float3(0.02 * sin(p.x * 9.0 + t * 2.1) + 0.012 * sin(p.z * 14.0 - t * 3.3), 1.0,
                                             0.02 * sin(p.z * 8.0 + t * 1.7) + 0.012 * sin(p.x * 12.0 + t * 2.9)));
                float3 r = reflect(d, wn);
                float rb;
                int rp;
                float3 rn;
                traceScene(p + wn * 0.01, r, invDir(r), true, rb, rp, rn);
                float3 rc;
                if (rp == -2) rc = sky(r);
                else
                {
                    float rl;
                    bool rg;
                    rc = fogged(shadeHit(rp, p + r * rb, rn, r, true, rl, rg), best + rb);
                }
                float f = 0.35 + 0.5 * pow(1.0 - saturate(dot(-d, wn)), 4.0);
                c = lerp(c * (1.0 - 0.35 * m), rc, f * m);
                c += m * 1.5 * pow(max(dot(r, gSun), 0.0), 300.0) * float3(1.0, 0.95, 0.85);
            }
        }
        c = fogged(c, best);
    }
    if (fx)
    {
        // Explosion fireball, the flame over the barrel, smoke and sparks (in front of the hit only).
        float3 b = boom();
        if (b.z > 0.0)
        {
            float3 oc = kBoomPos - vPos;
            float tc = dot(oc, d);
            if (tc > 0.0 && tc < best)
            {
                float dc = sqrt(max(0.0, dot(oc, oc) - tc * tc));
                float a = saturate(1.0 - dc / b.y);
                float3 col = lerp(float3(4.0, 3.6, 2.8), float3(3.0, 1.2, 0.3), saturate(b.x / 0.6)) * b.z;
                c = lerp(c, col, saturate(a * a * 1.5) * saturate(b.z * 2.0));
            }
        }
        float fl = fireFlicker();
        float3 fc = kFirePos + float3(0.08 * sin(gSeconds * 11.0), 0.15 * fl, 0.06 * cos(gSeconds * 9.0));
        float3 of = fc - vPos;
        float tf = dot(of, d);
        if (tf > 0.0 && tf < best)
        {
            float df2 = max(0.0, dot(of, of) - tf * tf);
            c += float3(3.0, 1.4, 0.4) * fl * exp(-df2 / 0.07);
        }
        [loop] for (int i = 0; i < SMOKE; ++i)
        {
            float age = frac(gSeconds * 0.22 + i / float(SMOKE));
            float3 cp = kFirePos + float3(2.7 * age * age + 0.3 * sin(i * 1.7 + age * 4.0), 0.4 + age * 5.5,
                                          0.3 * cos(i * 2.3 + age * 3.0));
            float rad = 0.25 + age * 1.1;
            float3 oc = cp - vPos;
            float tc = dot(oc, d);
            if (tc < 0.0 || tc > best) continue;
            float d2 = max(0.0, dot(oc, oc) - tc * tc);
            float a = exp(-d2 / (rad * rad) * 1.6) * (1.0 - age) * 0.7 * smoothstep(0.0, 0.08, age);
            float3 sc = lerp(float3(1.2, 0.55, 0.2) * fl, float3(0.30, 0.30, 0.32), saturate(age * 4.0));
            c = lerp(c, sc, a);
        }
        [loop] for (int j = 0; j < SPARKS; ++j)
        {
            float age = frac(gSeconds * 0.9 + j * 0.37);
            float3 cp = kFirePos + float3(0.5 * sin(j * 12.9) * age, 2.6 * age - 0.8 * age * age, 0.5 * cos(j * 7.1) * age);
            float3 oc = cp - vPos;
            float tc = dot(oc, d);
            if (tc < 0.0 || tc > best) continue;
            float d2 = max(0.0, dot(oc, oc) - tc * tc);
            c += float3(4.0, 2.0, 0.6) * (1.0 - age) * exp(-d2 / 0.0025);
        }
    }
    if (gFx[0].w > 0.5)
    {
        [loop] for (int k = 0; k < 3; ++k)  // halos around the lamps (light in the air)
        {
            float3 oc = kLamps[k] + float3(0, 0.25, 0) - vPos;
            float tc = dot(oc, d);
            if (tc < 0.0 || tc > best) continue;
            float d2 = max(0.0, dot(oc, oc) - tc * tc);
            c += float3(1.0, 0.75, 0.4) * lampLevel(k) * 0.35 * exp(-d2 / 0.5);
        }
        c *= 2.0;  // night exposure
    }
    return float3(tone(c.x), tone(c.y), tone(c.z));
}

)HLSL" R"HLSL(// SyntheticScene's game3d HUD: crosshair, HUD box with glyph cells, subtitle strokes (pixel exact).
float3 classicHud(int x, int y, float3 c)
{
    int w = int(gSize.x), h = int(gSize.y);
    float s = float(w) / 1280.0;
    int crossC = int(12 * s), crossT = max(1, int(1.5 * s + 0.5));
    int dx = x - w / 2, dy = y - h / 2;
    int ax = abs(dx), ay = abs(dy);
    bool bar = (ay <= crossT && ax >= 4 && ax <= crossC) || (ax <= crossT && ay >= 4 && ay <= crossC);
    bool edge = (ay <= crossT + 1 && ax >= 3 && ax <= crossC + 1) || (ax <= crossT + 1 && ay >= 3 && ay <= crossC + 1);
    if (bar) c = float3(1, 1, 1);
    else if (edge) c *= 0.2;
    int hudX0 = int(16 * s), hudY0 = int(16 * s);
    int hudX1 = hudX0 + int(220 * s), hudY1 = hudY0 + int(40 * s);
    if (x >= hudX0 && x < hudX1 && y >= hudY0 && y < hudY1)
    {
        float cellW = 8.0 * s, cellH = 12.0 * s;
        int cx = int(float(x - hudX0) / cellW), cy = int(float(y - hudY0) / cellH);
        float lxc = fmod(float(x - hudX0), cellW), lyc = fmod(float(y - hudY0), cellH);
        bool glyph = (hash3(cx, cy, 99u) & 3u) != 0 && lxc > 1.5 * s && lxc < 6.0 * s && lyc > 2.0 * s && lyc < 10.0 * s;
        c = glyph ? float3(0.95, 0.95, 0.85) : float3(0.05, 0.07, 0.10);
    }
    int subW = int(360 * s), subH = int(24 * s);
    int subX0 = (w - subW) / 2, subY0 = h - int(64 * s);
    if (x >= subX0 && x < subX0 + subW && y >= subY0 && y < subY0 + subH)
    {
        float subCellW = 12.0 * s, subCellH = float(subH);
        int cx = int(float(x - subX0) / subCellW);
        float lxc = fmod(float(x - subX0), subCellW), lyc = float(y - subY0);
        uint hh = hash3(cx, 7, 1234u);
        bool space = (hh & 7u) == 0u;
        float barY = (4.0 + float((hh >> 3) & 7u)) * s;
        bool vert = lxc > 3.0 * s && lxc < 6.0 * s && lyc > 3.0 * s && lyc < subCellH - 3.0 * s;
        bool horz = lxc > 1.0 * s && lxc < 10.0 * s && lyc > barY && lyc < barY + 3.0 * s;
        bool vertE = lxc > 2.0 * s && lxc < 7.0 * s && lyc > 2.0 * s && lyc < subCellH - 2.0 * s;
        bool horzE = lxc > 0.0 && lxc < 11.0 * s && lyc > barY - 1.0 * s && lyc < barY + 4.0 * s;
        if (!space && (vert || horz)) c = float3(1.0, 1.0, 0.95);
        else if (!space && (vertE || horzE)) c *= 0.15;
    }
    return c;
}

// Scene colour of a pixel (toned): n x n samples, with motion blur 4 sample times per pixel across the shutter.
float3 sceneColor(uint3 id)
{
    uint blur = gFx[2].x > 0.0 ? 4u : 1u;
    float jitter = blur > 1 ? hashF(int(id.x), int(id.y), gSeed + uint(gFx[3].x) * 7919u) : 0.0;
    float3 c = float3(0, 0, 0);
    for (uint b = 0; b < blur; ++b)
    {
        if (blur == 1)
        {
            vPos = gPos;
            vFwd = gFwd;
            vRight = gRight;
            vUp = gUp;
        }
        else
        {
            float f = gFx[2].x * (b + jitter) / float(blur);  // share of the way back to the previous camera
            vPos = lerp(gPos, gPrev[0].xyz, f);
            vFwd = normalize(lerp(gFwd, gPrev[1].xyz, f));
            vRight = normalize(lerp(gRight, gPrev[2].xyz, f));
            vUp = normalize(lerp(gUp, gPrev[3].xyz, f));
        }
        for (uint sy = 0; sy < gAA; ++sy)
            for (uint sx = 0; sx < gAA; ++sx)
            {
                float ox = (sx + 0.5) / gAA - 0.5, oy = (sy + 0.5) / gAA - 0.5;
                c += shadeSample(float(id.x) + ox, float(id.y) + oy);
            }
    }
    c /= float(gAA * gAA * blur);
    if (gFx[0].z > 0.0)
    {
        float2 q = (float2(id.xy) + 0.5) / float2(gSize) - float2(0.64, 0.80);
        q.x *= float(gSize.x) / float(gSize.y);
        c += float3(1.0, 0.8, 0.5) * gFx[0].z * 1.4 * exp(-dot(q, q) * 90.0);
    }
    return c;
}

// Over the (post-processed) scene: damage vignette, HUD, UI layer, latency flashes.
float3 finish(uint3 id, float3 c)
{
    if (gFx[0].x > 0.0)
    {
        float2 q = (float2(id.xy) + 0.5) / float2(gSize) * 2.0 - 1.0;
        float edge = saturate((length(q * float2(1.0, 0.8)) - 0.55) / 0.6);
        c = lerp(c, float3(0.55, 0.02, 0.02), gFx[0].x * 0.75 * edge * edge);
    }
    if (gFlags & 1u) c = classicHud(int(id.x), int(id.y), c);
    if (gFlags & 8u)
    {
        float4 o = gOverlay.Load(int3(id.xy, 0));
        c = c * (1.0 - o.a) + o.rgb;
    }
    if (gFlags & 2u) c = float3(1, 1, 1);
    if (gFlags & 4u)
    {
        int x0 = int(gSize.x) / 2 - 32, y0 = int(gSize.y) / 2 - 32;
        if (int(id.x) >= x0 && int(id.x) < x0 + 64 && int(id.y) >= y0 && int(id.y) < y0 + 64) c = float3(1, 1, 1);
    }
    return c;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint gi : SV_GroupIndex)
{
    for (uint k = gi; k < gPrimCount; k += 64) sP[k] = gPrims[k];
    GroupMemoryBarrierWithGroupSync();
    if (id.x >= gSize.x || id.y >= gSize.y) return;
    float3 c = sceneColor(id);
    if (gFlags & 16u)  // post-processing follows in a second pass
    {
        gOut[id.xy] = float4(saturate(c), 1.0);
        return;
    }
    gOut[id.xy] = float4(saturate(finish(id, c)), 1.0);
}

float3 sceneAt(float2 p)  // bilinear, p in pixels
{
    p = clamp(p - 0.5, float2(0, 0), float2(gSize) - 1.001);
    int2 i = int2(floor(p));
    float2 f = p - float2(i);
    float3 a = gScene.Load(int3(i, 0)).rgb, b = gScene.Load(int3(i + int2(1, 0), 0)).rgb;
    float3 c = gScene.Load(int3(i + int2(0, 1), 0)).rgb, d = gScene.Load(int3(i + int2(1, 1), 0)).rgb;
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// Post-processing of games: chromatic aberration (red outwards, blue inwards, growing to the edges), vignette,
// film grain that changes every frame (stronger in the mid tones); the HUD stays clean on top.
[numthreads(8, 8, 1)]
void post(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gSize.x || id.y >= gSize.y) return;
    float2 px = float2(id.xy) + 0.5;
    float2 q = px / float2(gSize) * 2.0 - 1.0;
    float3 c = gScene.Load(int3(id.xy, 0)).rgb;
    if (gFx[2].w > 0.0)
    {
        float2 shift = q * dot(q, q) * 2.5 * (float(gSize.y) / 720.0);
        c.r = sceneAt(px + shift).r;
        c.b = sceneAt(px - shift).b;
    }
    if (gFx[2].z > 0.0) c *= 1.0 - 0.38 * smoothstep(0.35, 1.15, length(q * float2(1.0, 0.85)));
    if (gFx[2].y > 0.0)
    {
        float g = hashF(int(id.x), int(id.y), gSeed + 101u + uint(gFx[3].x) * 7919u) - 0.5;
        float lum = dot(c, float3(0.333, 0.334, 0.333));
        c += g * 0.09 * (0.35 + lum * (1.0 - lum) * 2.6);
    }
    gOut[id.xy] = float4(saturate(finish(id, c)), 1.0);
}
)HLSL";

struct GpuPrim {
    float lo[3];
    int32_t kind;
    float hi[3];
    int32_t material;
    uint32_t seed;
    int32_t walker;
    uint32_t pad[2];
};
static_assert(sizeof(GpuPrim) == 48, "matches the HLSL Prim");

struct alignas(16) FrameCb {
    float pos[3];
    float seconds;
    float fwd[3];
    float tanX;
    float right[3];
    float tanY;
    float up[3];
    uint32_t primCount;
    float sun[3];
    uint32_t seed;
    uint32_t size[2];
    uint32_t aa;
    uint32_t flags;
    float walker[kMaxWalkers][4];
    float fx[4][4];
    float prev[4][4];
};

}  // namespace

bool Game3DGpu::init(ID3D11Device* device, const Game3D& scene, std::string* error) {
    scene_ = &scene;
    const auto& prims = scene.prims();
    if (prims.size() > static_cast<size_t>(kMaxPrims) || scene.walkerCount() > kMaxWalkers) {
        if (error) *error = "game3d: too many primitives for the GPU renderer";
        return false;
    }
    // No FXC optimisation: at level 3 the compiler inlined and unrolled the whole shader (two traces, two surface
    // shadings, particle loops) for 13-18 s at start-up, during which the test game presented nothing (a capture
    // started then saw no frames). Skipped, it compiles in ~2 s and runs faster (1080p: 429 vs 356 FPS): the
    // driver optimises the bytecode anyway.
    Microsoft::WRL::ComPtr<ID3DBlob> code, log;
    if (FAILED(D3DCompile(kShader, std::strlen(kShader), "game3d", nullptr, nullptr, "main", "cs_5_0",
                          D3DCOMPILE_SKIP_OPTIMIZATION, 0, &code, &log))) {
        if (error) *error = std::string("game3d shader: ") + (log ? static_cast<const char*>(log->GetBufferPointer()) : "?");
        return false;
    }
    if (FAILED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &cs_))) {
        if (error) *error = "game3d: CreateComputeShader";
        return false;
    }
    code.Reset();
    log.Reset();
    if (FAILED(D3DCompile(kShader, std::strlen(kShader), "game3d", nullptr, nullptr, "post", "cs_5_0",
                          D3DCOMPILE_SKIP_OPTIMIZATION, 0, &code, &log)) ||
        FAILED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &postCs_))) {
        if (error) *error = std::string("game3d post: ") + (log ? static_cast<const char*>(log->GetBufferPointer()) : "?");
        return false;
    }
    device_ = device;
    std::vector<GpuPrim> data(prims.size());
    for (size_t i = 0; i < prims.size(); ++i) {
        const Game3D::Prim& p = prims[i];
        GpuPrim& g = data[i];
        g.lo[0] = p.lo.x; g.lo[1] = p.lo.y; g.lo[2] = p.lo.z;
        g.hi[0] = p.hi.x; g.hi[1] = p.hi.y; g.hi[2] = p.hi.z;
        g.kind = p.kind;
        g.material = p.material;
        g.seed = p.seed;
        g.walker = p.walker;
        g.pad[0] = g.pad[1] = 0;
    }
    primCount_ = static_cast<uint32_t>(data.size());
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(std::max<size_t>(1, data.size()) * sizeof(GpuPrim));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(GpuPrim);
    D3D11_SUBRESOURCE_DATA init{data.data(), 0, 0};
    if (data.empty() || FAILED(device->CreateBuffer(&bd, &init, &prims_)) ||
        FAILED(device->CreateShaderResourceView(prims_.Get(), nullptr, &primsSrv_))) {
        if (error) *error = "game3d: primitive buffer";
        return false;
    }
    D3D11_BUFFER_DESC cd{};
    cd.ByteWidth = sizeof(FrameCb);
    cd.Usage = D3D11_USAGE_DEFAULT;
    cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&cd, nullptr, &cb_))) {
        if (error) *error = "game3d: constant buffer";
        return false;
    }
    return true;
}

void Game3DGpu::render(ID3D11DeviceContext* ctx, ID3D11UnorderedAccessView* target, int width, int height,
                       const View& v) {
    constexpr float kPi = 3.14159265358979f;
    const Game3D::Camera& cam = v.cam;
    FrameCb cb{};
    auto basis = [](const Game3D::Camera& c, Vec3& fwd, Vec3& right, Vec3& up) {
        const float sy = std::sin(c.yaw), cy = std::cos(c.yaw), sp = std::sin(c.pitch), cp = std::cos(c.pitch);
        fwd = Vec3{sy * cp, sp, cy * cp};
        right = Vec3{cy, 0.0f, -sy};
        up = Vec3{fwd.y * right.z - fwd.z * right.y, fwd.z * right.x - fwd.x * right.z, fwd.x * right.y - fwd.y * right.x};
    };
    Vec3 fwd, right, up;
    basis(cam, fwd, right, up);
    {
        Vec3 pf, pr, pu;
        const Game3D::Camera& pc = v.motionBlur > 0.0f ? v.prevCam : cam;
        basis(pc, pf, pr, pu);
        const Vec3 rows[4] = {pc.pos, pf, pr, pu};
        for (int i = 0; i < 4; ++i) {
            cb.prev[i][0] = rows[i].x;
            cb.prev[i][1] = rows[i].y;
            cb.prev[i][2] = rows[i].z;
        }
    }
    cb.pos[0] = cam.pos.x; cb.pos[1] = cam.pos.y; cb.pos[2] = cam.pos.z;
    cb.fwd[0] = fwd.x; cb.fwd[1] = fwd.y; cb.fwd[2] = fwd.z;
    cb.right[0] = right.x; cb.right[1] = right.y; cb.right[2] = right.z;
    cb.up[0] = up.x; cb.up[1] = up.y; cb.up[2] = up.z;
    cb.seconds = static_cast<float>(v.seconds);
    cb.tanY = std::tan(0.5f * cam.fovY * kPi / 180.0f);
    cb.tanX = cb.tanY * static_cast<float>(width) / static_cast<float>(height);
    cb.primCount = primCount_;
    // At night the moon takes the sun's place (direction for light, shadows and the sky).
    const float ml = std::sqrt(0.35f * 0.35f + 0.55f * 0.55f + 0.6f * 0.6f);
    const Vec3 sun = v.night ? Vec3{0.35f / ml, 0.55f / ml, -0.6f / ml} : scene_->sun();
    cb.sun[0] = sun.x; cb.sun[1] = sun.y; cb.sun[2] = sun.z;
    cb.seed = scene_->seed();
    cb.size[0] = static_cast<uint32_t>(width);
    cb.size[1] = static_cast<uint32_t>(height);
    cb.aa = static_cast<uint32_t>(std::clamp(v.aa, 1, 4));
    cb.flags = (v.classicHud ? 1u : 0u) | (v.flash == 1 ? 2u : 0u) | (v.flash == 2 ? 4u : 0u) | (v.overlay ? 8u : 0u);
    for (int w = 0; w < scene_->walkerCount(); ++w) {
        const Vec3 o = scene_->walkerOffset(w, static_cast<float>(v.seconds));
        cb.walker[w][0] = o.x; cb.walker[w][1] = o.y; cb.walker[w][2] = o.z;
    }
    cb.fx[0][0] = v.damage;
    cb.fx[0][1] = v.effects ? 1.0f : 0.0f;
    cb.fx[0][2] = v.effects ? v.muzzle : 0.0f;
    cb.fx[0][3] = v.night ? 1.0f : 0.0f;
    cb.fx[1][0] = v.lightDir.x;
    cb.fx[1][1] = v.lightDir.y;
    cb.fx[1][2] = v.lightDir.z;
    cb.fx[1][3] = v.night && v.flashlight ? 1.0f : 0.0f;
    cb.fx[2][0] = std::clamp(v.motionBlur, 0.0f, 1.0f);
    cb.fx[2][1] = v.grain ? 1.0f : 0.0f;
    cb.fx[2][2] = v.vignette ? 1.0f : 0.0f;
    cb.fx[2][3] = v.chromatic ? 1.0f : 0.0f;
    cb.fx[3][0] = static_cast<float>(v.frame % 65536u);
    const bool post = v.grain || v.vignette || v.chromatic;
    if (post) {
        D3D11_TEXTURE2D_DESC td{};
        if (sceneTex_) sceneTex_->GetDesc(&td);
        if (!sceneTex_ || td.Width != static_cast<UINT>(width) || td.Height != static_cast<UINT>(height)) {
            sceneUav_.Reset();
            sceneSrv_.Reset();
            sceneTex_.Reset();
            td = D3D11_TEXTURE2D_DESC{};
            td.Width = static_cast<UINT>(width);
            td.Height = static_cast<UINT>(height);
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device_->CreateTexture2D(&td, nullptr, &sceneTex_)) ||
                FAILED(device_->CreateUnorderedAccessView(sceneTex_.Get(), nullptr, &sceneUav_)) ||
                FAILED(device_->CreateShaderResourceView(sceneTex_.Get(), nullptr, &sceneSrv_)))
                sceneTex_.Reset();
        }
    }
    const bool twoPass = post && sceneTex_;
    if (twoPass) cb.flags |= 16u;
    ctx->UpdateSubresource(cb_.Get(), 0, nullptr, &cb, 0, 0);
    ID3D11Buffer* cbs = cb_.Get();
    ID3D11ShaderResourceView* srvs[3] = {primsSrv_.Get(), v.overlay, nullptr};
    ID3D11UnorderedAccessView* out = twoPass ? sceneUav_.Get() : target;
    ID3D11UnorderedAccessView* noUav = nullptr;
    ID3D11ShaderResourceView* noSrv[3] = {nullptr, nullptr, nullptr};
    ctx->CSSetShader(cs_.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cbs);
    ctx->CSSetShaderResources(0, 3, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, &out, nullptr);
    ctx->Dispatch(static_cast<UINT>((width + 7) / 8), static_cast<UINT>((height + 7) / 8), 1);
    if (twoPass) {  // post-processing: the first pass's image -> target
        ctx->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
        srvs[2] = sceneSrv_.Get();
        ctx->CSSetShader(postCs_.Get(), nullptr, 0);
        ctx->CSSetShaderResources(0, 3, srvs);
        ctx->CSSetUnorderedAccessViews(0, 1, &target, nullptr);
        ctx->Dispatch(static_cast<UINT>((width + 7) / 8), static_cast<UINT>((height + 7) / 8), 1);
    }
    ctx->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
    ctx->CSSetShaderResources(0, 3, noSrv);
}

}  // namespace gfg
