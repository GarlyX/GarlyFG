#include "game_hud.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr float kPi = 3.14159265358979f;
const char* const kModeIds[] = {"full", "minimal", "classic", "off"};
const char* const kModeNames[] = {"tam (oyun HUD'u)", "sade (nişangâh + altyazı)", "klasik (CPU referansı)", "kapalı"};

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

struct Line {
    const char* speaker;
    const char* text;  // '\n' splits two lines
};
const Line kSubtitles[] = {
    {"Ece", "Avlunun doğu tarafı temiz görünüyor."},
    {"Mert", "Sandıkların arkasını da kontrol et,\norada bir şey kıpırdadı."},
    {"Ece", "Revakın altından geçiyorum, beni gözden kaybetme."},
    {"Mert", "Çitin yanındaki geçit kilitli. Başka bir yol bulmalıyız."},
    {"Ece", "Kuzeydeki binanın pencerelerinde hareket gördüm,\nhemen saklan!"},
    {"Mert", "Tamam, yavaşça ilerle. Acele etme."},
    {"Ece", "Mermim azalıyor, yeniden doldurmam lazım."},
    {"Mert", "Ağacın gölgesinde bekle, ben önden gidiyorum."},
};
constexpr int kSubtitleCount = static_cast<int>(sizeof(kSubtitles) / sizeof(kSubtitles[0]));
constexpr float kObjX = 0.0f, kObjZ = 23.0f;  // objective: the north gate

// Weapon timeline: a burst of 6 shots (0.15 s apart) every 5 s; the 30-round magazine is empty after 5 bursts and
// reloaded during the 6th cycle (2 s).
struct Weapon {
    int ammo, reserve;
    bool firing, reloading;
    float sinceShot;  // seconds since the last shot (large when not firing)
    int shot;         // shot index in the burst
};
Weapon weaponAt(double t) {
    Weapon w{};
    const long long burst = static_cast<long long>(std::floor(t / 5.0));
    const float phase = static_cast<float>(t - burst * 5.0);
    const int mag = static_cast<int>(burst % 6);
    w.reserve = 120 - 30 * static_cast<int>((burst / 6) % 4);
    w.sinceShot = 10.0f;
    if (mag == 5) {
        w.reloading = phase < 2.0f;
        w.ammo = w.reloading ? 0 : 30;
        return w;
    }
    w.firing = phase < 0.9f;
    w.shot = std::min(5, static_cast<int>(phase / 0.15f));
    const int fired = w.firing ? w.shot + 1 : 6;
    w.ammo = 30 - 6 * mag - fired;
    w.sinceShot = w.firing ? phase - w.shot * 0.15f : phase - 0.75f;
    return w;
}

}  // namespace

float muzzleFlash(double seconds) {
    const Weapon w = weaponAt(seconds);
    return w.firing && w.sinceShot < 0.05f ? 1.0f - w.sinceShot / 0.05f : 0.0f;
}

const char* hudModeId(HudMode m) { return kModeIds[static_cast<int>(m)]; }
const char* hudModeName(HudMode m) { return kModeNames[static_cast<int>(m)]; }
bool parseHudMode(const std::string& s, HudMode& out) {
    for (int i = 0; i < static_cast<int>(HudMode::Count); ++i)
        if (s == kModeIds[i]) {
            out = static_cast<HudMode>(i);
            return true;
        }
    return false;
}

float GameHud::draw(UiCanvas& ui, const State& st) {
    for (const Rect& r : drawn_) ui.clear(r.x, r.y, r.w, r.h);
    drawn_.clear();
    const float dt = lastSeconds_ < 0.0 ? 0.0f : static_cast<float>(std::clamp(st.seconds - lastSeconds_, 0.0, 0.25));
    lastSeconds_ = st.seconds;

    // Hits every 7.3 s: health -14 (regenerates after 2 s), a red vignette for 0.45 s.
    const int hit = static_cast<int>(std::floor(st.seconds / 7.3));
    const float sinceHit = static_cast<float>(st.seconds - hit * 7.3);
    if (hit != lastHit_) {
        if (lastHit_ >= 0) health_ = std::max(20.0f, health_ - 14.0f);
        lastHit_ = hit;
    }
    if (sinceHit > 2.0f) health_ = std::min(100.0f, health_ + 4.0f * dt);
    stamina_ = std::clamp(stamina_ + (st.speed > 5.0f ? -18.0f : 12.0f) * dt, 0.0f, 100.0f);
    const float damage = sinceHit < 0.45f ? 1.0f - sinceHit / 0.45f : 0.0f;
    if (st.mode == HudMode::Off || st.mode == HudMode::Classic) return st.mode == HudMode::Off ? 0.0f : damage;

    const float s = static_cast<float>(ui.height()) / 720.0f;
    const Weapon w = weaponAt(st.seconds);
    const float spread = w.firing ? 7.0f * s * std::max(0.0f, 1.0f - w.sinceShot / 0.3f) : 0.0f;
    const bool hitMarker = w.firing && (w.shot % 2) == 0 && w.sinceShot > 0.05f && w.sinceShot < 0.17f;
    crosshair(ui, st, s, spread, hitMarker && st.mode == HudMode::Full);
    subtitles(ui, st, s);
    if (st.mode != HudMode::Full) return 0.0f;

    minimap(ui, st, s);
    compass(ui, st, s);
    const int W = ui.width(), H = ui.height();
    // Health and stamina, bottom left.
    {
        const int x = static_cast<int>(24 * s), y = H - static_cast<int>(74 * s);
        const int bw = static_cast<int>(220 * s), bh = std::max(6, static_cast<int>(12 * s));
        const int px = std::max(9, static_cast<int>(13 * s));
        ui.text(x, y, widen(std::string("CAN  ") + std::to_string(static_cast<int>(health_ + 0.5f))), px, 0xFFFFFF, 0.95f,
                1, true);
        const int by = y + px + static_cast<int>(6 * s);
        ui.fillRect(x, by, bw, bh, 0x000000, 0.55f);
        ui.fillRect(x + 1, by + 1, static_cast<int>((bw - 2) * health_ / 100.0f), bh - 2,
                    health_ < 40.0f ? 0xFF3030 : 0xE04848, 0.95f);
        const int sy = by + bh + static_cast<int>(5 * s), sh = std::max(3, static_cast<int>(6 * s));
        ui.fillRect(x, sy, bw, sh, 0x000000, 0.55f);
        ui.fillRect(x + 1, sy + 1, static_cast<int>((bw - 2) * stamina_ / 100.0f), std::max(1, sh - 2), 0xC8E050, 0.95f);
        track(x - 4, y - 4, bw + 8, sy + sh - y + 8);
    }
    // Weapon and ammo, bottom right: the number changes with every shot of a burst.
    {
        const int xr = W - static_cast<int>(28 * s), y = H - static_cast<int>(96 * s);
        const int smallPx = std::max(9, static_cast<int>(13 * s)), big = std::max(16, static_cast<int>(40 * s)),
                  mid = std::max(11, static_cast<int>(20 * s));
        ui.text(xr, y, L"TÜFEK", smallPx, 0xD0D0D0, 0.9f, 1, true, UiCanvas::Right);
        const std::wstring reserve = widen("/ " + std::to_string(w.reserve));
        const int rw = ui.text(xr, y + smallPx + static_cast<int>(4 * s) + (big - mid), reserve, mid, 0xC0C0C0, 0.9f, 1,
                               false, UiCanvas::Right);
        ui.text(xr - rw - static_cast<int>(8 * s), y + smallPx + static_cast<int>(4 * s), widen(std::to_string(w.ammo)), big,
                w.ammo <= 6 ? 0xFF6060 : 0xFFFFFF, 0.95f, 2, true, UiCanvas::Right);
        if (w.reloading && std::fmod(st.seconds, 0.5) < 0.3)
            ui.text(xr, y - smallPx - static_cast<int>(6 * s), L"YENİDEN DOLDURULUYOR", smallPx, 0xFFD040, 1.0f, 1, true,
                    UiCanvas::Right);
        const int bw = static_cast<int>(260 * s);
        track(xr - bw, y - smallPx - static_cast<int>(12 * s), bw + 4, smallPx * 2 + big + static_cast<int>(30 * s));
    }
    return damage;
}

void GameHud::crosshair(UiCanvas& ui, const State&, float s, float spread, bool hitMarker) {
    const int cx = ui.width() / 2, cy = ui.height() / 2;
    const int gap = static_cast<int>(5 * s + spread), len = std::max(4, static_cast<int>(9 * s)),
              t = std::max(2, static_cast<int>(2 * s + 0.5f));
    auto bars = [&](int grow, uint32_t rgb, float a) {
        ui.fillRect(cx + gap - grow, cy - t / 2 - grow, len + 2 * grow, t + 2 * grow, rgb, a);
        ui.fillRect(cx - gap - len - grow, cy - t / 2 - grow, len + 2 * grow, t + 2 * grow, rgb, a);
        ui.fillRect(cx - t / 2 - grow, cy + gap - grow, t + 2 * grow, len + 2 * grow, rgb, a);
        ui.fillRect(cx - t / 2 - grow, cy - gap - len - grow, t + 2 * grow, len + 2 * grow, rgb, a);
    };
    bars(1, 0x000000, 0.6f);
    bars(0, 0xFFFFFF, 0.95f);
    const int r = gap + len + 4;
    if (hitMarker) {  // an X around the crosshair
        const int a = static_cast<int>(7 * s), b = static_cast<int>(14 * s);
        HDC dc = ui.beginShape(cx - b - 4, cy - b - 4, 2 * b + 9, 2 * b + 9);
        HPEN pen = CreatePen(PS_SOLID, std::max(2, static_cast<int>(2.5f * s)), RGB(255, 255, 255));
        HGDIOBJ old = SelectObject(dc, pen);
        for (int sx : {-1, 1})
            for (int sy : {-1, 1}) {
                MoveToEx(dc, cx + sx * a, cy + sy * a, nullptr);
                LineTo(dc, cx + sx * b, cy + sy * b);
            }
        SelectObject(dc, old);
        DeleteObject(pen);
        ui.endShape(0xFFFFFF, 0.95f);
    }
    const int rr = std::max(r, static_cast<int>(16 * s)) + 2;
    track(cx - rr, cy - rr, 2 * rr + 1, 2 * rr + 1);
}

void GameHud::subtitles(UiCanvas& ui, const State& st, float s) {
    const double period = 4.0;
    const long long idx = static_cast<long long>(std::floor(st.seconds / period));
    if (st.seconds - idx * period > 3.2) return;  // a short gap between lines
    const Line& l = kSubtitles[idx % kSubtitleCount];
    const int px = std::max(12, static_cast<int>(22 * s)), outline = std::max(1, static_cast<int>(2 * s + 0.5f));
    const int lineH = px + static_cast<int>(8 * s);
    std::string text = l.text;
    std::vector<std::string> lines;
    for (size_t p = 0;;) {
        const size_t q = text.find('\n', p);
        lines.push_back(text.substr(p, q == std::string::npos ? std::string::npos : q - p));
        if (q == std::string::npos) break;
        p = q + 1;
    }
    int y = ui.height() - static_cast<int>(108 * s) - lineH * (static_cast<int>(lines.size()) - 1);
    const std::wstring speaker = widen(std::string(l.speaker) + ": ");
    int maxW = 0;
    for (size_t i = 0; i < lines.size(); ++i, y += lineH) {
        const std::wstring body = widen(lines[i]);
        const int sw = i == 0 ? ui.textWidth(speaker, px, true) : 0, bw = ui.textWidth(body, px);
        const int x = ui.width() / 2 - (sw + bw) / 2;
        if (i == 0) ui.text(x, y, speaker, px, 0xFFD060, 1.0f, outline, true);
        ui.text(x + sw, y, body, px, 0xFFFFFF, 1.0f, outline);
        maxW = std::max(maxW, sw + bw);
        track(x - outline - 4, y - outline - 4, sw + bw + 2 * outline + 8, lineH + 2 * outline + 8);
    }
}

void GameHud::minimap(UiCanvas& ui, const State& st, float s) {
    const int size = static_cast<int>(190 * s), x0 = static_cast<int>(16 * s), y0 = static_cast<int>(16 * s);
    const float cx = x0 + size * 0.5f, cy = y0 + size * 0.5f, scale = 3.2f * s;  // pixels per metre
    const float sy = std::sin(st.cam.yaw), cyaw = std::cos(st.cam.yaw);
    auto toMap = [&](float wx, float wz, POINT& p) {  // the view direction points up
        const float dx = wx - st.cam.pos.x, dz = wz - st.cam.pos.z;
        const float u = dx * cyaw - dz * sy, v = dx * sy + dz * cyaw;
        p.x = static_cast<LONG>(std::lround(cx + u * scale));
        p.y = static_cast<LONG>(std::lround(cy - v * scale));
    };
    ui.fillRect(x0, y0, size, size, 0x101418, 0.62f);
    struct Group {
        int material;
        uint32_t rgb;
    };
    const Group groups[] = {{1, 0x9A7F6A}, {2, 0xB8B8B8}, {3, 0xC08A4A}, {4, 0x505050}, {7, 0x3C8A3C}};
    const auto& prims = world_.prims();
    for (const Group& g : groups) {
        HDC dc = ui.beginShape(x0 + 1, y0 + 1, size - 2, size - 2);
        bool any = false;
        for (const auto& p : prims) {
            if (p.walker >= 0 || p.material != g.material) continue;
            any = true;
            if (p.kind == 1) {  // tree crown
                POINT c;
                toMap(p.lo.x, p.lo.z, c);
                const int r = std::max(2, static_cast<int>(p.hi.x * scale));
                Ellipse(dc, c.x - r, c.y - r, c.x + r, c.y + r);
                continue;
            }
            POINT q[4];
            toMap(p.lo.x, p.lo.z, q[0]);
            toMap(p.hi.x, p.lo.z, q[1]);
            toMap(p.hi.x, p.hi.z, q[2]);
            toMap(p.lo.x, p.hi.z, q[3]);
            Polygon(dc, q, 4);
        }
        if (any) ui.endShape(g.rgb, 0.9f);
        else ui.endShape(g.rgb, 0.0f);
    }
    // Characters (red) and the objective (yellow, kept on the map's edge).
    HDC dc = ui.beginShape(x0 + 1, y0 + 1, size - 2, size - 2);
    const int dr = std::max(2, static_cast<int>(3.5f * s));
    for (int i = 0; i < world_.walkerCount(); ++i) {
        const gfg::Vec3 o = world_.walkerOffset(i, static_cast<float>(st.seconds));
        POINT c;
        toMap(o.x, o.z, c);
        Ellipse(dc, c.x - dr, c.y - dr, c.x + dr, c.y + dr);
    }
    ui.endShape(0xFF4040, 0.95f);
    POINT obj;
    toMap(kObjX, kObjZ, obj);
    obj.x = std::clamp<LONG>(obj.x, x0 + dr + 2, x0 + size - dr - 3);
    obj.y = std::clamp<LONG>(obj.y, y0 + dr + 2, y0 + size - dr - 3);
    dc = ui.beginShape(x0 + 1, y0 + 1, size - 2, size - 2);
    const POINT diamond[4] = {{obj.x, obj.y - dr - 2}, {obj.x + dr + 2, obj.y}, {obj.x, obj.y + dr + 2}, {obj.x - dr - 2, obj.y}};
    Polygon(dc, diamond, 4);
    ui.endShape(0xFFD040, 1.0f);
    // The player: an arrow in the centre pointing up (the view direction).
    dc = ui.beginShape(x0 + 1, y0 + 1, size - 2, size - 2);
    const int a = std::max(4, static_cast<int>(7 * s));
    const POINT arrow[4] = {{static_cast<LONG>(cx), static_cast<LONG>(cy - a)},
                            {static_cast<LONG>(cx + a * 0.7f), static_cast<LONG>(cy + a * 0.8f)},
                            {static_cast<LONG>(cx), static_cast<LONG>(cy + a * 0.35f)},
                            {static_cast<LONG>(cx - a * 0.7f), static_cast<LONG>(cy + a * 0.8f)}};
    Polygon(dc, arrow, 4);
    ui.endShape(0xFFFFFF, 1.0f);
    ui.fillRect(x0, y0, size, 1, 0xFFFFFF, 0.5f);
    ui.fillRect(x0, y0 + size - 1, size, 1, 0xFFFFFF, 0.5f);
    ui.fillRect(x0, y0, 1, size, 0xFFFFFF, 0.5f);
    ui.fillRect(x0 + size - 1, y0, 1, size, 0xFFFFFF, 0.5f);
    track(x0 - 2, y0 - 2, size + 4, size + 4);
}

void GameHud::compass(UiCanvas& ui, const State& st, float s) {
    const int w = static_cast<int>(400 * s), h = static_cast<int>(30 * s);
    const int x0 = ui.width() / 2 - w / 2, y0 = static_cast<int>(12 * s);
    ui.fillRect(x0, y0, w, h, 0x000000, 0.45f);
    const float yawDeg = st.cam.yaw * 180.0f / kPi;
    const float pxPerDeg = w / 100.0f;  // +-50 degrees visible
    const char* const names[] = {"K", "KD", "D", "GD", "G", "GB", "B", "KB"};
    const int labelPx = std::max(9, static_cast<int>(13 * s));
    const int first = static_cast<int>(std::ceil((yawDeg - 48.0f) / 5.0f)) * 5;
    for (int d = first; d <= yawDeg + 48.0f; d += 5) {
        const int x = x0 + w / 2 + static_cast<int>(std::lround((d - yawDeg) * pxPerDeg));
        const int dm = ((d % 360) + 360) % 360;
        if (dm % 45 == 0) {
            ui.text(x, y0 + static_cast<int>(3 * s), widen(names[dm / 45]), labelPx, dm == 0 ? 0xFF6050 : 0xFFFFFF, 1.0f, 0,
                    true, UiCanvas::Center);
            continue;
        }
        const int th = dm % 15 == 0 ? static_cast<int>(9 * s) : static_cast<int>(5 * s);
        ui.fillRect(x, y0 + h - th - static_cast<int>(3 * s), std::max(1, static_cast<int>(s)), th, 0xFFFFFF, 0.8f);
    }
    // Objective bearing and the centre mark.
    const float dx = kObjX - st.cam.pos.x, dz = kObjZ - st.cam.pos.z;
    float rel = std::atan2(dx, dz) * 180.0f / kPi - yawDeg;
    rel = rel - 360.0f * std::floor((rel + 180.0f) / 360.0f);
    if (std::fabs(rel) < 48.0f) {
        const int x = x0 + w / 2 + static_cast<int>(rel * pxPerDeg);
        const int d = std::max(3, static_cast<int>(5 * s));
        ui.fillRect(x - d / 2, y0 + h - d - static_cast<int>(2 * s), d, d, 0xFFD040, 1.0f);
    }
    ui.fillRect(x0 + w / 2 - 1, y0, 2, h, 0xFFD040, 0.9f);
    const int dist = static_cast<int>(std::lround(std::hypot(dx, dz)));
    const int px = std::max(9, static_cast<int>(13 * s));
    ui.text(ui.width() / 2, y0 + h + static_cast<int>(6 * s),
            widen("Görev: kuzey kapısına ulaş  ·  " + std::to_string(dist) + " m"), px, 0xF0F0F0, 0.95f, 1, false,
            UiCanvas::Center);
    track(x0 - 2, y0 - 2, w + 4, h + px * 2 + static_cast<int>(16 * s));
}
