// Page contents of the main window.
#include "gui/main_window.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>

#include "diagnostics.hpp"
#include "live/counter_renderer.hpp"
#include "texts.hpp"

namespace gfg::gui {

using app::fmt;
namespace txt = app::txt;

Rgb logLineColor(const std::string& s) {
    if (s.rfind("HATA", 0) == 0 || s.find("hatası") != std::string::npos) return theme::kBad;
    if (s.rfind("UYARI", 0) == 0) return theme::kWarn;
    return theme::kDim;
}

namespace {

constexpr float kGap = 18.0f;
constexpr float kOptionRowH = 72.0f;

bool isOnOff(const app::Option& o) {
    return o.values.size() == 2 && (o.values[0].rfind("Açık", 0) == 0 || o.values[1].rfind("Açık", 0) == 0);
}
bool onOffValue(const app::Option& o) { return o.values[o.index].rfind("Açık", 0) == 0; }

TextStyle caps() {
    TextStyle s;
    s.size = 11.0f;
    s.weight = 700;
    s.color = theme::kMuted;
    return s;
}

// Rounds a chart maximum up to a readable step.
float niceMax(float v, float step) { return std::max(step, std::ceil(v * 1.12f / step) * step); }

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Option controls
// ---------------------------------------------------------------------------------------------------------------

float MainWindow::optionControl(int opt, const RectF& r) {
    const app::Option& o = app_.options()[opt];
    const std::string id = std::string("opt.") + app::kOptKeys[opt];
    if (isOnOff(o)) {
        const bool on = onOffValue(o);
        if (ui_.toggle(id, {r.x, r.y, 52.0f, r.h}, on) != on) app_.setOption(opt, 1 - o.index);
        return 52.0f;
    }
    const float segW = ui_.segmentedWidth(o.values);
    int next = o.index;
    float used = r.w;
    if (o.values.size() <= 4 && segW <= r.w) {
        used = std::max(segW, std::min(r.w, 200.0f));
        next = ui_.segmented(id, {r.right() - used, r.y, used, r.h}, o.values, o.index);
    } else {
        next = ui_.combo(id, r, o.values, o.index);
    }
    if (next != o.index) app_.setOption(opt, next);
    return used;
}

float MainWindow::optionRow(int opt, float x, float y, float w) {
    const app::Option& o = app_.options()[opt];
    float cw = 280.0f;
    if (isOnOff(o)) cw = 52.0f;
    else if (o.values.size() <= 4) cw = std::min(420.0f, std::max(200.0f, ui_.segmentedWidth(o.values)));
    const float textW = w - cw - 48.0f;
    TextStyle l;
    l.size = 14.0f;
    l.weight = 600;
    l.vcenter = false;
    g_.text(o.label, {x, y + 14.0f, textW, 22.0f}, l);
    TextStyle h;
    h.size = 12.5f;
    h.color = theme::kDim;
    h.wrap = true;
    h.vcenter = false;
    g_.text(app::optionHelp(opt), {x, y + 37.0f, textW, kOptionRowH - 40.0f}, h);
    const RectF ctl{isOnOff(o) ? x + w - 52.0f : x + w - cw, y + (kOptionRowH - 34.0f) * 0.5f, cw, 34.0f};
    optionControl(opt, ctl);
    return kOptionRowH;
}

float MainWindow::quickSettings(const RectF& r) {
    const bool adaptive = app_.adaptiveMode();
    struct Item {
        const char* label;
        int opt;
    };
    std::vector<Item> items = {{"ÇARPAN", app::kMultiplier}};
    if (adaptive) items.push_back({"HEDEF FPS", app::kTarget});
    items.push_back({"KALİTE", app::kQuality});
    items.push_back({"GECİKME", app::kLatency});
    const float h = 52.0f + 62.0f * items.size() + 48.0f + 54.0f;
    ui_.card({r.x, r.y, r.w, h}, "Hızlı ayarlar", icons::kFlash);
    float y = r.y + 52.0f;
    const float x = r.x + 18.0f, w = r.w - 36.0f;
    for (const Item& it : items) {
        g_.text(it.label, {x, y, w, 16.0f}, caps());
        const app::Option& o = app_.options()[it.opt];
        const RectF ctl{x, y + 20.0f, w, 34.0f};
        int next = o.index;
        if (o.values.size() <= 4 && ui_.segmentedWidth(o.values) <= w)
            next = ui_.segmented(std::string("qs.") + app::kOptKeys[it.opt], ctl, o.values, o.index);
        else
            next = ui_.combo(std::string("qs.") + app::kOptKeys[it.opt], ctl, o.values, o.index);
        if (next != o.index) app_.setOption(it.opt, next);
        y += 62.0f;
    }
    // Overlay counter switch
    TextStyle t;
    t.size = 13.0f;
    g_.text("Overlay FPS sayacı", {x, y + 4.0f, w - 60.0f, 34.0f}, t);
    const app::Option& c = app_.options()[app::kCounter];
    const bool on = onOffValue(c);
    if (ui_.toggle("qs.counter", {x + w - 44.0f, y + 4.0f, 44.0f, 34.0f}, on) != on)
        app_.setOption(app::kCounter, 1 - c.index);
    y += 48.0f;
    if (ui_.button("qs.all", {x, y, w, 36.0f}, "Tüm ayarlar", ButtonKind::Ghost, icons::kSettings))
        setPage(Page::Settings);
    return h;
}

// ---------------------------------------------------------------------------------------------------------------
// Oyun Modu
// ---------------------------------------------------------------------------------------------------------------

float MainWindow::pageGame(const RectF& r) {
#if defined(GARLYFG_HAS_LIVE)
    pageTitle(r, "Oyun Modu",
              "Frame Gen'i çalışan bir oyuna uygular: pencere yakalanır, ara kareler GPU'da üretilir, oyuna kod "
              "enjekte edilmez.");
    const RectF body{r.x, r.y + 78.0f, r.w, r.h - 78.0f};
    return app_.liveRunning() ? pageGameLive(body) : pageGameIdle(body);
#else
    pageTitle(r, "Oyun Modu", "Bu derleme D3D11 olmadan yapıldı: oyun modu yok, Demo ve Test sayfasını kullanın.");
    return r.y + 60.0f;
#endif
}

float MainWindow::pageGameIdle(const RectF& r) {
#if defined(GARLYFG_HAS_LIVE)
    const float qsW = 360.0f;
    const float listW = r.w - qsW - kGap;
    const float cardH = std::max(470.0f, r.h);
    const RectF card{r.x, r.y, listW, cardH};
    ui_.card(card, "Oyun penceresi", icons::kWindow);

    const auto& wins = app_.windows();
    bool found = false;
    for (const auto& w : wins) found = found || w.hwnd == pickHwnd_;
    if (!found) pickHwnd_ = app_.suggestedWindow() >= 0 ? wins[app_.suggestedWindow()].hwnd : 0;

    // Header buttons
    if (ui_.button("game.refresh", {card.right() - 112.0f, card.y + 10.0f, 96.0f, 30.0f}, "Yenile", ButtonKind::Ghost,
                   icons::kRefresh)) {
        app_.refreshWindows();
        lastWindowScan_ = nowSeconds();
    }
    if (ui_.button("game.test", {card.right() - 252.0f, card.y + 10.0f, 132.0f, 30.0f}, "Test oyunu",
                   ButtonKind::Ghost, icons::kPlay, !app_.testGameStarting()))
        app_.launchTestGame();

    TextStyle d;
    d.size = 12.5f;
    d.color = app_.testGameStarting() ? theme::kWarn : theme::kDim;
    g_.text(app_.testGameStarting() ? "Test oyunu açılıyor; penceresi gelince oyun modu kendiliğinden başlar…"
                                    : "Pencereli veya kenarlıksız tam ekran bir oyun seçin · çift tık: hemen başlat",
            {card.x + 18.0f, card.y + 44.0f, card.w - 36.0f, 22.0f}, d);

    const RectF list{card.x + 8.0f, card.y + 76.0f, card.w - 16.0f, card.h - 76.0f - 76.0f};
    g_.fill({list.x + 8.0f, list.y - 1.0f, list.w - 16.0f, 1.0f}, theme::kBorder);
    const float off = ui_.beginScroll("scroll.windows", list);
    float y = list.y + 6.0f - off;
    uintptr_t startNow = 0;
    std::string startTitle;
    if (wins.empty()) {
        TextStyle e;
        e.size = 13.0f;
        e.color = theme::kMuted;
        e.align = Align::Center;
        g_.text(txt::kYakalanabilirPencereBulunamadiR, {list.x, y + 40.0f, list.w, 30.0f}, e);
        y += 110.0f;
    }
    for (size_t i = 0; i < wins.size(); ++i) {
        const auto& w = wins[i];
        const RectF row{list.x + 4.0f, y, list.w - 14.0f, 52.0f};
        const bool sel = w.hwnd == pickHwnd_;
        if (ui_.row("win" + std::to_string(i), row, sel)) pickHwnd_ = w.hwnd;
        if (ui_.doubleClicked(row)) {
            startNow = w.hwnd;
            startTitle = w.title;
        }
        TextStyle t;
        t.size = 14.0f;
        t.weight = sel ? 600 : 400;
        t.color = sel ? theme::kWhite : theme::kText;
        float badgeW = 0;
        if (static_cast<int>(i) == app_.suggestedWindow()) {
            ui_.badge(row.right() - 96.0f, row.y + 16.0f, "ÖNERİLEN", theme::kAccent, theme::kWhite, &badgeW);
            badgeW += 12.0f;
        }
        g_.text(w.title.empty() ? std::string("(başlıksız)") : w.title,
                {row.x + 16.0f, row.y + 6.0f, row.w - 140.0f - badgeW, 22.0f}, t);
        TextStyle sub;
        sub.size = 12.0f;
        sub.color = theme::kMuted;
        g_.text(w.process + "  ·  " + std::to_string(w.width) + "×" + std::to_string(w.height) +
                    (w.minimized ? "  ·  küçültülmüş (açılınca başlar)" : ""),
                {row.x + 16.0f, row.y + 27.0f, row.w - 140.0f, 20.0f}, sub);
        y += 54.0f;
    }
    ui_.endScroll(y + off - list.y + 6.0f);

    // Start
    std::string selTitle;
    for (const auto& w : wins)
        if (w.hwnd == pickHwnd_) selTitle = w.title;
    if (ui_.button("game.start", {card.x + 18.0f, card.bottom() - 62.0f, card.w - 36.0f, 46.0f}, "OYUN MODUNU BAŞLAT",
                   ButtonKind::Primary, icons::kPlay, pickHwnd_ != 0)) {
        startNow = pickHwnd_;
        startTitle = selTitle;
    }
    if (startNow) app_.startLive(startNow, startTitle);

    // Right column
    const RectF right{r.right() - qsW, r.y, qsW, r.h};
    const float qh = quickSettings(right);
    const RectF tip{right.x, right.y + qh + kGap, qsW, 150.0f};
    ui_.card(tip, "İpucu", icons::kInfo);
    TextStyle tt;
    tt.size = 12.5f;
    tt.color = theme::kDim;
    tt.wrap = true;
    tt.vcenter = false;
    g_.text((app_.hotkeyName(0).empty() ? std::string("Oyun Modu kısayolu kapalı (Ayarlar > Kısayollar). ")
                                        : "Oyundayken " + app_.hotkeyName(0) +
                                              " ile o anda öndeki oyuna Frame Gen uygulanır; GarlyFG'ye geçmeniz gerekmez. ") +
                "Overlay yalnızca oyun öndeyken görünür ve tıklamaları oyuna geçirir.",
            {tip.x + 18.0f, tip.y + 44.0f, tip.w - 36.0f, tip.h - 52.0f}, tt);
    return std::max(card.bottom(), tip.bottom());
#else
    return r.y;
#endif
}

float MainWindow::pageGameLive(const RectF& r) {
#if defined(GARLYFG_HAS_LIVE)
    const LiveStats s = app_.liveStats();
    float y = r.y;

    // Banner: target, state, auto start, stop.
    const RectF banner{r.x, y, r.w, 88.0f};
    ui_.card(banner);
    g_.fill({banner.x, banner.y, 4.0f, banner.h}, theme::kAccent);
    const float pulse = 0.55f + 0.45f * static_cast<float>(std::sin(nowSeconds() * 4.0));
    g_.circle(banner.x + 26.0f, banner.y + 26.0f, 5.0f, theme::kAccent, pulse);
    TextStyle lab = caps();
    lab.color = theme::kAccent;
    g_.text("ÇALIŞIYOR", {banner.x + 40.0f, banner.y + 16.0f, 200.0f, 20.0f}, lab);
    TextStyle tt;
    tt.face = Face::Heading;
    tt.size = 19.0f;
    tt.weight = 600;
    g_.text(s.target.empty() ? app_.liveTitle() : s.target, {banner.x + 20.0f, banner.y + 34.0f, banner.w - 470.0f, 28.0f},
            tt);
    TextStyle st;
    st.size = 12.5f;
    st.color = s.overlayVisible ? theme::kGood : theme::kWarn;
    g_.text(s.status + "  ·  " + std::to_string(s.width) + "×" + std::to_string(s.height) + "  ·  " + s.device,
            {banner.x + 20.0f, banner.y + 60.0f, banner.w - 470.0f, 20.0f}, st);
    if (ui_.button("live.stop", {banner.right() - 166.0f, banner.y + 22.0f, 148.0f, 44.0f}, "DURDUR",
                   ButtonKind::Primary, icons::kStop))
        app_.stopLive();
    TextStyle as;
    as.size = 13.0f;
    as.align = Align::Right;
    g_.text("Bu oyunda otomatik başlat", {banner.right() - 456.0f, banner.y + 22.0f, 214.0f, 44.0f}, as);
    if (ui_.toggle("live.auto", {banner.right() - 230.0f, banner.y + 22.0f, 48.0f, 44.0f}, app_.autoStart()) !=
        app_.autoStart())
        app_.toggleAutoStart();
    y += banner.h + 14.0f;

    if (!s.warning.empty()) {
        const RectF wb{r.x, y, r.w, 44.0f};
        g_.fillRound(wb, 6.0f, 0x2E2108);
        g_.strokeRound(wb, 6.0f, 0x5A4010);
        g_.icon(icons::kWarning, {wb.x + 12.0f, wb.y, 24.0f, wb.h}, 15.0f, theme::kWarn);
        TextStyle w;
        w.size = 13.0f;
        w.color = theme::kWarn;
        g_.text(s.warning, {wb.x + 44.0f, wb.y, wb.w - 56.0f, wb.h}, w);
        y += wb.h + 14.0f;
    }

    // Big numbers
    const double ratio = s.ratio > 0 ? s.ratio : app_.multiplier();
    const float tileW = (r.w - 3 * 16.0f) / 4.0f;
    statTile({r.x, y, tileW, 96.0f}, "GERÇEK FPS", fmt("%.1f", s.captureFps), "oyun", theme::kText);
    statTile({r.x + (tileW + 16.0f), y, tileW, 96.0f}, "ÇIKIŞ FPS", fmt("%.1f", s.outputFps),
             fmt("/ %.0f Hz", s.refreshHz), theme::kAccent);
    statTile({r.x + 2 * (tileW + 16.0f), y, tileW, 96.0f}, "KARE ORANI", fmt("%.2f", ratio),
             s.targetFps > 0 ? "x kesirli" : "x sabit", theme::kText);
    statTile({r.x + 3 * (tileW + 16.0f), y, tileW, 96.0f}, "GECİKME", fmt("%.1f", s.latencyMs),
             s.extrapolating ? "ms · tahmin" : "ms", s.latencyMs > 20.0 ? theme::kWarn : theme::kGood);
    y += 96.0f + 16.0f;

    // Graphs: last 60 s of the telemetry
    const float gw = (r.w - 16.0f) * 0.5f;
    const std::vector<float> realV = telemetry_.values(&TelemetrySample::realFps, 60.0);
    const std::vector<float> outV = telemetry_.values(&TelemetrySample::outFps, 60.0);
    const std::vector<float> workV = telemetry_.values(&TelemetrySample::workMs, 60.0);
    float fpsMax = static_cast<float>(std::max({s.refreshHz, s.targetFps, s.captureFps * ratio}));
    for (float v : outV) fpsMax = std::max(fpsMax, v);
    graph({r.x, y, gw, 240.0f}, "Kare hızı", {realV, outV}, {0x8A8A8A, theme::kAccent}, {"Gerçek", "Çıkış"},
          niceMax(fpsMax, 40.0f), "FPS");
    const float budget = s.captureFps > 0 ? static_cast<float>(1000.0 / s.captureFps) : 0.0f;
    float workMax = budget;
    for (float v : workV) workMax = std::max(workMax, v);
    graph({r.x + gw + 16.0f, y, gw, 240.0f}, "GPU iş yükü / gerçek kare", {workV}, {theme::kAccent}, {"İş"},
          niceMax(std::max(workMax, 1.0f), 4.0f), "ms", budget);
    y += 240.0f + 16.0f;

    // Details + quick settings
    const float qsW = 360.0f;
    const float dw = r.w - qsW - 16.0f;
    struct Kv {
        std::string k, v;
        Rgb c;
    };
    std::vector<Kv> rows;
    rows.push_back({"Cihaz", s.device.empty() ? "-" : s.device, theme::kText});
    rows.push_back({"Hareket", fmt("%.2f ms (GPU)", s.motionMs), theme::kText});
    rows.push_back({"Ara kare", fmt("%.2f ms (GPU) / kare", s.interpMs), theme::kText});
    rows.push_back({"Present", fmt("%.2f ms", s.presentMs), s.presentMs > 10 ? theme::kBad : theme::kText});
    rows.push_back({"Akış ölçeği", std::string(flowLevelName(s.flowLevel)) + (s.autoFlow ? " (otomatik)" : ""),
                    theme::kText});
    rows.push_back({"Yakalama", (s.captureApi.empty() ? std::string("-") : s.captureApi) + (s.hdr ? " · HDR" : "") +
                                    (s.hags < 0 ? "" : (s.hags ? txt::kHagsAcik : txt::kHagsKapali)),
                    theme::kText});
    rows.push_back({"Yakalama yolu", fmt("bekleme %.2f ms", s.acquireMs) + fmt(" · aktarım %.2f ms", s.pushMs),
                    theme::kText});
    rows.push_back({"Ekrana çıkış", s.displayLatencyMs > 0 ? fmt("%.1f ms", s.displayLatencyMs) : std::string("-"),
                    theme::kText});
    rows.push_back({"Kareler", std::to_string(s.realFrames) + " gerçek · " + std::to_string(s.generatedFrames) +
                                   " üretilmiş", theme::kText});
    rows.push_back({"Atlanan", std::to_string(s.droppedCaptures) + " yakalama", theme::kText});
    rows.push_back({"Sahne kesmesi", std::to_string(s.sceneCuts) + (s.sceneChange ? txt::kSuAnKesme : ""), theme::kText});
    rows.push_back({"Vblank kilidi", s.vblankLocked ? "açık · " + std::to_string(s.displayDrops) + " atlanan"
                                                    : std::string(txt::kKapali2), theme::kText});
    rows.push_back({"GPU önceliği", s.gpuPriority > 0 ? "+" + std::to_string(s.gpuPriority) : std::string(txt::kVarsayilan),
                    s.gpuPriority > 0 ? theme::kGood : theme::kDim});
    if (s.vramMb > 0) rows.push_back({"VRAM", fmt(txt::k0fMbGarlyfgSureci, s.vramMb), theme::kText});
    if (s.uneven > 0 || s.worstIntervalMs > 0)
        rows.push_back({"Düzensiz aralık", std::to_string(s.uneven) + fmt(" / sn · en uzun %.1f ms", s.worstIntervalMs),
                        s.uneven > 0 ? theme::kWarn : theme::kText});
    if (s.recoveries > 0)
        rows.push_back({"Kurtarma", std::to_string(s.recoveries) + " kez (" + s.lastRecovery + ")", theme::kWarn});
    if (s.crossAdapter) rows.push_back({"Ekran GPU'su", s.displayGpu + " (çift GPU)", theme::kWarn});
    if (s.powerSaver)
        rows.push_back({txt::kGucTasarrufu2, s.integratedGpu ? txt::kAcikTumlesikGpuPerformans : txt::kAcik2, theme::kText});
    if (s.halfRate) rows.push_back({"Hız", "yarım hız (GPU dolu)", theme::kWarn});
    const int perCol = static_cast<int>((rows.size() + 1) / 2);
    const float detH = 56.0f + perCol * 26.0f + 46.0f;
    const RectF det{r.x, y, dw, detH};
    ui_.card(det, "Ayrıntılar", icons::kInfo);
    const float colW = (dw - 54.0f) * 0.5f;
    for (int c = 0; c < 2; ++c) {
        float yy = det.y + 50.0f;
        for (int i = c * perCol; i < std::min(static_cast<int>(rows.size()), (c + 1) * perCol); ++i)
            kv(det.x + 18.0f + c * (colW + 18.0f), yy, colW, rows[i].k, rows[i].v, rows[i].c);
    }
    TextStyle note;
    note.size = 12.0f;
    note.color = theme::kMuted;
    note.wrap = true;
    note.vcenter = false;
    g_.text(s.captureApi == "DXGI" ? txt::kDxgiYakalamaOverlayEkran
                                   : "Oyun içi sayaçlar (RTSS / Afterburner) yalnız oyunun FPS'ini görür; GarlyFG çıkışını "
                                     "overlay'deki sayaç ve bu sayfa gösterir.",
            {det.x + 18.0f, det.bottom() - 42.0f, det.w - 36.0f, 36.0f}, note);
    const float qh = quickSettings({r.right() - qsW, y, qsW, detH});
    return y + std::max(detH, qh);
#else
    return r.y;
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// Ayarlar
// ---------------------------------------------------------------------------------------------------------------

float MainWindow::pageSettings(const RectF& r) {
    pageTitle(r, "Ayarlar",
              "Değişiklikler anında kaydedilir; oyun modu çalışıyorsa yeni ayarlarla yeniden başlatılır (FPS sayacı yeniden başlatmadan değişir).");
    float y = r.y + 78.0f;
    std::vector<int> basic = {app::kMultiplier};
    if (app_.adaptiveMode()) basic.push_back(app::kTarget);
    for (int o : {app::kQuality, app::kFlow, app::kLatency, app::kSceneDetect, app::kAdapter})
        basic.push_back(o);
    const std::vector<int> adv = {app::kBackend, app::kCaptureApi, app::kHud, app::kFallback, app::kPower,
                                  app::kNeural};

    auto section = [&](const std::vector<int>& opts, float top, const char* title, wchar_t icon) {
        const float h = 52.0f + kOptionRowH * opts.size() + 8.0f;
        ui_.card({r.x, top, r.w, h}, title, icon);
        float yy = top + 50.0f;
        for (size_t i = 0; i < opts.size(); ++i) {
            if (i > 0) g_.fill({r.x + 18.0f, yy, r.w - 36.0f, 1.0f}, theme::kBorder);
            yy += optionRow(opts[i], r.x + 18.0f, yy, r.w - 36.0f);
        }
        return top + h;
    };
    y = section(basic, y, "Temel", icons::kSettings) + kGap;
    y += counterDesigner({r.x, y, r.w, 0.0f}) + kGap;
#if defined(GARLYFG_HAS_LIVE)
    y = hotkeySettings({r.x, y, r.w, 0.0f}) + kGap;
#endif

    // Advanced, collapsible.
    const bool advOn = app_.advanced();
    if (advOn) {
        const float end = section(adv, y, "Gelişmiş", icons::kDemo);
        TextStyle t;
        t.size = 12.5f;
        t.color = theme::kDim;
        t.align = Align::Right;
        g_.text("Göster", {r.right() - 160.0f, y + 10.0f, 84.0f, 26.0f}, t);
        if (!ui_.toggle("adv.toggle", {r.right() - 66.0f, y + 10.0f, 48.0f, 26.0f}, true)) app_.setAdvanced(false);
        y = end;
    } else {
        const RectF c{r.x, y, r.w, 84.0f};
        ui_.card(c, "Gelişmiş", icons::kDemo);
        TextStyle t;
        t.size = 12.5f;
        t.color = theme::kDim;
        g_.text("Backend, yakalama yöntemi, HUD koruma, hızlı hareket fallback, güç tasarrufu, nöral "
                "iyileştirme",
                {c.x + 18.0f, c.y + 46.0f, c.w - 140.0f, 24.0f}, t);
        TextStyle s2 = t;
        s2.align = Align::Right;
        g_.text("Göster", {r.right() - 160.0f, y + 10.0f, 84.0f, 26.0f}, s2);
        if (ui_.toggle("adv.toggle", {r.right() - 66.0f, y + 10.0f, 48.0f, 26.0f}, false)) app_.setAdvanced(true);
        y = c.bottom();
    }
    TextStyle f;
    f.size = 12.0f;
    f.color = theme::kMuted;
    g_.text("Ayar dosyası: " + app::settingsPath(), {r.x, y + 12.0f, r.w, 20.0f}, f);
    return y + 34.0f;
}

#if defined(GARLYFG_HAS_LIVE)
// In-game shortcuts: one drop-down per action; a combination another program holds is marked (it cannot be
// registered), and choosing another one registers it at once.
float MainWindow::hotkeySettings(const RectF& r) {
    const char* labels[3] = {"Frame Gen aç / kapat", "Çarpanı değiştir", "FPS sayacını göster / gizle"};
    const float rowH = 56.0f;
    const float h = 52.0f + rowH * 3 + 34.0f;
    ui_.card({r.x, r.y, r.w, h}, "Kısayollar (oyundayken)", icons::kFlash);
    float y = r.y + 50.0f;
    const std::vector<std::string>& choices = app::hotkeyChoices();
    for (int i = 0; i < 3; ++i) {
        if (i > 0) g_.fill({r.x + 18.0f, y, r.w - 36.0f, 1.0f}, theme::kBorder);
        TextStyle l;
        l.size = 14.0f;
        l.weight = 600;
        g_.text(labels[i], {r.x + 18.0f, y + 6.0f, r.w - 360.0f, 24.0f}, l);
        const std::string& cur = app_.hotkeyName(i);
        const bool ok = cur.empty() || app_.hotkeyRegistered(i);
        TextStyle st;
        st.size = 12.5f;
        st.color = ok ? theme::kDim : theme::kWarn;
        g_.text(cur.empty() ? std::string("kapalı")
                            : ok ? "kayıtlı, oyun öndeyken çalışır" : "başka bir program kullanıyor: başka bir tuş seçin",
                {r.x + 18.0f, y + 30.0f, r.w - 360.0f, 20.0f}, st);
        std::vector<std::string> values = choices;
        int idx = app::hotkeyChoiceIndex(cur);
        if (idx < 0) {
            values.push_back(cur);  // set by hand in the settings file
            idx = static_cast<int>(values.size()) - 1;
        }
        const int next = ui_.combo("hotkey" + std::to_string(i), {r.right() - 298.0f, y + 11.0f, 280.0f, 34.0f}, values, idx);
        if (next != idx) app_.setHotkey(i, next == 0 ? std::string() : values[static_cast<size_t>(next)]);
        y += rowH;
    }
    TextStyle f;
    f.size = 12.0f;
    f.color = theme::kMuted;
    g_.text("Kısayollar yalnız bu pencere açıkken çalışır; garlyfg-cli ile oyun modunda kısayol yoktur.",
            {r.x + 18.0f, y + 6.0f, r.w - 36.0f, 20.0f}, f);
    return r.y + h;
}
#endif

// FPS counter designer: every look / content option of the in-game counter with a real-size preview drawn by the
// same renderer as the overlay. Changes apply to a running game mode at once.
float MainWindow::counterDesigner(const RectF& r) {
    const CounterStyle orig = app_.counterStyle();
    CounterStyle st = orig;
    const app::Option& vis = app_.options()[app::kCounter];
    const bool shown = vis.values[vis.index].rfind("Açık", 0) == 0;

    const float pad = 18.0f;
    const float previewW = std::min(440.0f, r.w * 0.42f);
    const float leftW = r.w - previewW - 3 * pad;
    const float labelW = 150.0f;
    const float ctlX = r.x + pad + labelW, ctlW = leftW - labelW;
    const float rowH = 46.0f;

    // Item chips: lay out first (they wrap) to know the card height.
    struct ItemChip {
        unsigned bit;
        const char* label;
    };
    const ItemChip items[] = {{kCounterMultiplier, "Çarpan"},     {kCounterRealFps, "Oyun FPS"},
                              {kCounterOutputFps, "Çıkış FPS"},   {kCounterLatency, "Gecikme"},
                              {kCounterRatio, "Kare oranı"},      {kCounterGpuTime, "GPU süresi"},
                              {kCounterGraph, "Kare süresi grafiği"}};
    TextStyle chipText;
    chipText.size = 12.5f;
    chipText.weight = 600;
    std::vector<RectF> chipRects;
    {
        float cx = 0, cy = 0;
        for (const ItemChip& it : items) {
            const float w = g_.measure(it.label, chipText) + 44.0f;
            if (cx > 0 && cx + w > ctlW) {
                cx = 0;
                cy += 40.0f;
            }
            chipRects.push_back({cx, cy, w, 32.0f});
            cx += w + 8.0f;
        }
    }
    const float chipsH = chipRects.back().bottom();
    const int rows = 9;
    const float h = 56.0f + rows * rowH + chipsH + 16.0f + 62.0f;
    ui_.card({r.x, r.y, r.w, h}, "FPS sayacı (oyun içi)", icons::kSpeed);
    {
        TextStyle t;
        t.size = 12.5f;
        t.color = theme::kDim;
        t.align = Align::Right;
        g_.text(shown ? "Gösteriliyor" : "Gizli", {r.right() - 180.0f, r.y + 10.0f, 104.0f, 26.0f}, t);
        if (ui_.toggle("cnt.show", {r.right() - 66.0f, r.y + 10.0f, 48.0f, 26.0f}, shown) != shown)
            app_.setOption(app::kCounter, 1 - vis.index);
    }

    float y = r.y + 54.0f;
    TextStyle lab;
    lab.size = 13.0f;
    lab.weight = 600;
    auto label = [&](const char* text) { g_.text(text, {r.x + pad, y, labelW - 10.0f, rowH - 10.0f}, lab); };
    auto seg = [&](const char* id, const std::vector<std::string>& values, int index) {
        const float w = std::min(ctlW, std::max(ui_.segmentedWidth(values), 260.0f));
        return ui_.segmented(id, {ctlX, y + 2.0f, w, 32.0f}, values, index);
    };

    label("Konum");
    st.corner = seg("cnt.corner", {"Sol üst", "Sağ üst", "Sol alt", "Sağ alt"}, st.corner);
    y += rowH;

    label("Boyut");
    {
        const float scales[] = {0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 2.5f};
        int idx = 1;
        for (int i = 0; i < 6; ++i)
            if (std::fabs(scales[i] - st.scale) < 0.01f) idx = i;
        const int n = seg("cnt.scale", {"%75", "%100", "%125", "%150", "%200", "%250"}, idx);
        if (n != idx) st.scale = scales[n];
    }
    y += rowH;

    label("Yazı tipi");
    {
        int idx = 0;
        for (size_t i = 0; i < fonts_.size(); ++i)
            if (fonts_[i] == st.font) idx = static_cast<int>(i);
        const float cw = std::min(260.0f, ctlW - 130.0f);
        const int n = ui_.combo("cnt.font", {ctlX, y + 2.0f, cw, 32.0f}, fonts_, idx);
        if (n != idx && n >= 0 && n < static_cast<int>(fonts_.size())) st.font = fonts_[n];
        st.bold = ui_.chip("cnt.bold", {ctlX + cw + 12.0f, y + 2.0f, 92.0f, 32.0f}, "Kalın", st.bold);
    }
    y += rowH;

    const std::vector<Rgb> palette = {0xFFFFFF, 0xFF002B, 0x2BD67B, 0x00D6BE, 0x4DA3FF, 0xFFB02E, 0xFFE14D, 0xC77DFF};
    label("Değer rengi");
    st.color = ui_.swatches("cnt.color", ctlX + 3.0f, y + 4.0f, palette, st.color);
    y += rowH;
    label("Vurgu rengi");
    st.accent = ui_.swatches("cnt.accent", ctlX + 3.0f, y + 4.0f, palette, st.accent);
    y += rowH;

    label("Arka plan");
    {
        const int levels[] = {0, 30, 60, 85};
        int idx = 2;
        int best = 1000;
        for (int i = 0; i < 4; ++i)
            if (std::abs(levels[i] - st.background) < best) {
                best = std::abs(levels[i] - st.background);
                idx = i;
            }
        const int n = seg("cnt.bg", {"Yok", "%30", "%60", "%85"}, idx);
        if (n != idx) st.background = levels[n];
    }
    y += rowH;

    label("Kontur");
    {
        st.shadow = ui_.toggle("cnt.shadow", {ctlX, y + 4.0f, 48.0f, 28.0f}, st.shadow);
        TextStyle d;
        d.size = 12.5f;
        d.color = theme::kDim;
        g_.text("Yazının çevresinde koyu çizgi (arka plansız da okunur).", {ctlX + 60.0f, y, ctlW - 60.0f, 36.0f}, d);
    }
    y += rowH;

    label("Düzen");
    st.list = seg("cnt.list", {"Tek satır", "Liste (etiketli)"}, st.list ? 1 : 0) == 1;
    y += rowH;

    label("Kenar boşluğu");
    {
        const int margins[] = {0, 8, 16, 32, 64};
        int idx = 2;
        int best = 1000;
        for (int i = 0; i < 5; ++i)
            if (std::abs(margins[i] - st.margin) < best) {
                best = std::abs(margins[i] - st.margin);
                idx = i;
            }
        const int n = seg("cnt.margin", {"0", "8 px", "16 px", "32 px", "64 px"}, idx);
        if (n != idx) st.margin = margins[n];
    }
    y += rowH;

    label("Gösterilenler");
    for (size_t i = 0; i < chipRects.size(); ++i) {
        const RectF cr{ctlX + chipRects[i].x, y + 2.0f + chipRects[i].y, chipRects[i].w, chipRects[i].h};
        const bool on = (st.items & items[i].bit) != 0;
        if (ui_.chip(std::string("cnt.item") + std::to_string(i), cr, items[i].label, on) != on) st.items ^= items[i].bit;
    }
    y += chipsH + 16.0f;

    g_.fill({r.x + pad, y, leftW, 1.0f}, theme::kBorder);
    if (ui_.button("cnt.reset", {r.x + pad, y + 12.0f, 170.0f, 36.0f}, "Varsayılana dön", ButtonKind::Ghost,
                   icons::kRefresh))
        st = CounterStyle{};
    {
        TextStyle d;
        d.size = 12.0f;
        d.color = theme::kMuted;
        g_.text(app_.liveRunning() ? "Değişiklikler oyundaki sayaca anında uygulanır."
                                   : "Değişiklikler kaydedilir; oyun modu başlayınca uygulanır.",
                {r.x + pad + 184.0f, y + 12.0f, leftW - 190.0f, 36.0f}, d);
    }

    // Preview: one corner of a 1080p game picture with the counter at its real size.
    const RectF pv{r.right() - pad - previewW, r.y + 54.0f, previewW, h - 54.0f - pad};
    g_.fillRound(pv, 6.0f, 0x0A0A0A);
    g_.pushClip(pv);
    g_.gradientV({pv.x, pv.y, pv.w, pv.h * 0.62f}, 0x1B1D2A, 1.0f, 0x6A3424, 1.0f);
    g_.gradientV({pv.x, pv.y + pv.h * 0.62f, pv.w, pv.h * 0.38f}, 0x2A1A14, 1.0f, 0x0E0A09, 1.0f);
    g_.circle(pv.x + pv.w * 0.62f, pv.y + pv.h * 0.6f, pv.h * 0.12f, 0xFF8A3D, 0.55f);
    for (int i = 0; i < 7; ++i) {  // a few hills
        const float cx = pv.x + pv.w * (i / 6.0f);
        g_.circle(cx, pv.y + pv.h * 0.72f, pv.h * (0.14f + 0.05f * (i % 3)), 0x1A110F);
    }
    if (shown) {
        CounterValues v;
        const app::Option& m = app_.options()[app::kMultiplier];
        v.multiplier = m.index < 3 ? m.index + 2 : 0;
        v.realFps = 49;
        v.outputFps = v.multiplier > 0 ? 49.0 * v.multiplier : 165;
        v.latencyMs = 14.2;
        v.ratio = v.outputFps / v.realFps;
        v.gpuMs = 2.6;
        float graph[32];
        for (int i = 0; i < 32; ++i) graph[i] = 0.45f + 0.06f * static_cast<float>(std::sin(i * 1.7)) + (i == 21 ? 0.32f : 0.0f);
        const float textPx = live::CounterRenderer::textPxFor(1080, st.scale);
        const D2D1_SIZE_F sz = counterPreview_->measure(st, v, graph, 32, textPx);
        const float mg = static_cast<float>(st.margin);
        const bool right = st.corner == 1 || st.corner == 3, bottom = st.corner >= 2;
        const float cx = right ? pv.right() - mg - sz.width : pv.x + mg;
        const float cy = bottom ? pv.bottom() - mg - sz.height : pv.y + mg;
        counterPreview_->draw(g_.target(), st, v, graph, 32, textPx, std::round(cx), std::round(cy));
    } else {
        TextStyle t;
        t.size = 13.0f;
        t.color = theme::kDim;
        t.align = Align::Center;
        g_.text("Sayaç gizli", pv, t);
    }
    g_.popClip();
    g_.strokeRound(pv, 6.0f, theme::kBorder);
    {
        TextStyle t = caps();
        g_.fillRound({pv.x + (st.corner == 0 || st.corner == 2 ? pv.w - 196.0f : 8.0f), pv.bottom() - 30.0f, 188.0f, 22.0f},
                     3.0f, 0x000000, 0.55f);
        t.align = Align::Center;
        g_.text("ÖNİZLEME · GERÇEK BOYUT (1080p)",
                {pv.x + (st.corner == 0 || st.corner == 2 ? pv.w - 196.0f : 8.0f), pv.bottom() - 30.0f, 188.0f, 22.0f}, t);
    }

    const bool changed = st.corner != orig.corner || st.scale != orig.scale || st.margin != orig.margin ||
                         st.font != orig.font || st.bold != orig.bold || st.color != orig.color ||
                         st.accent != orig.accent || st.background != orig.background || st.shadow != orig.shadow ||
                         st.list != orig.list || st.items != orig.items;
    if (changed) app_.setCounterStyle(st);
    return h;
}

// ---------------------------------------------------------------------------------------------------------------
// Profiller
// ---------------------------------------------------------------------------------------------------------------

float MainWindow::pageProfiles(const RectF& r) {
    pageTitle(r, "Oyun Profilleri", txt::kHerOyununAyarlariAyri2);
#if defined(GARLYFG_HAS_LIVE)
    const RectF card{r.x, r.y + 78.0f, r.w, std::max(380.0f, r.h - 78.0f)};
    ui_.card(card, "Profiller", icons::kProfiles);
    const std::string dir = std::filesystem::path(app::profilePath("x")).parent_path().string();
    if (ui_.button("prof.refresh", {card.right() - 112.0f, card.y + 10.0f, 96.0f, 30.0f}, "Yenile", ButtonKind::Ghost,
                   icons::kRefresh))
        app_.refreshProfiles();
    if (ui_.button("prof.folder", {card.right() - 252.0f, card.y + 10.0f, 132.0f, 30.0f}, "Klasörü aç",
                   ButtonKind::Ghost, icons::kFolder)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        openPath(dir);
    }
    const auto& list = app_.profiles();
    const int n = static_cast<int>(list.size());
    profSel_ = std::clamp(profSel_, 0, std::max(0, n - 1));
    const float nameW = std::max(200.0f, card.w * 0.34f);
    const float hy = card.y + 54.0f;
    g_.text("OYUN", {card.x + 26.0f, hy, nameW, 18.0f}, caps());
    g_.text("AYARLAR", {card.x + 26.0f + nameW, hy, 300.0f, 18.0f}, caps());
    TextStyle cr = caps();
    cr.align = Align::Right;
    g_.text("OTOMATİK BAŞLATMA", {card.right() - 240.0f, hy, 220.0f, 18.0f}, cr);
    g_.fill({card.x + 16.0f, hy + 24.0f, card.w - 32.0f, 1.0f}, theme::kBorder);
    const RectF list0{card.x + 8.0f, hy + 26.0f, card.w - 16.0f, card.bottom() - 80.0f - (hy + 26.0f)};
    const float off = ui_.beginScroll("scroll.profiles", list0);
    float y = list0.y + 4.0f - off;
    if (n == 0) {
        TextStyle e;
        e.size = 13.0f;
        e.color = theme::kMuted;
        e.align = Align::Center;
        g_.text(txt::kHenuzProfilYokBir, {list0.x, y + 40.0f, list0.w, 30.0f}, e);
        y += 110.0f;
    }
    for (int i = 0; i < n; ++i) {
        const auto& p = list[i];
        const RectF row{list0.x + 4.0f, y, list0.w - 14.0f, 48.0f};
        const bool sel = i == profSel_;
        if (ui_.row("prof" + std::to_string(i), row, sel)) {
            profSel_ = i;
            profDeleteArmed_ = false;
        }
        TextStyle t;
        t.size = 14.0f;
        t.weight = sel ? 600 : 400;
        t.color = sel ? theme::kWhite : theme::kText;
        g_.text(p.exe, {row.x + 14.0f, row.y, nameW - 10.0f, row.h}, t);
        if (p.exe == app_.liveProcess() && app_.liveRunning())
            ui_.badge(row.x + 14.0f + std::min(nameW - 90.0f, g_.measure(p.exe, t) + 10.0f), row.y + 14.0f, "AÇIK",
                      theme::kAccent);
        TextStyle s;
        s.size = 13.0f;
        s.color = theme::kDim;
        g_.text(p.summary, {row.x + 18.0f + nameW, row.y, row.w - nameW - 120.0f, row.h}, s);
        if (ui_.toggle("prof.auto" + std::to_string(i), {row.right() - 60.0f, row.y, 48.0f, row.h}, p.autoStart) !=
            p.autoStart) {
            app_.toggleProfileAutoStart(i);
            break;  // the list was re-read
        }
        y += 50.0f;
    }
    ui_.endScroll(y + off - list0.y + 4.0f);

    // Actions for the selected profile
    const float by = card.bottom() - 62.0f;
    g_.fill({card.x + 16.0f, by - 12.0f, card.w - 32.0f, 1.0f}, theme::kBorder);
    if (ui_.button("prof.load", {card.x + 18.0f, by, 170.0f, 42.0f}, "Ayarları yükle", ButtonKind::Primary,
                   icons::kDownload, n > 0)) {
        app_.loadProfile(profSel_);
        profDeleteArmed_ = false;
    }
    if (ui_.button("prof.write", {card.x + 200.0f, by, 220.0f, 42.0f}, "Geçerli ayarları yaz", ButtonKind::Secondary,
                   icons::kSave, n > 0)) {
        app_.writeProfile(profSel_);
        profDeleteArmed_ = false;
    }
    if (ui_.button("prof.delete", {card.right() - 200.0f, by, 182.0f, 42.0f},
                   profDeleteArmed_ ? "Silmeyi onayla" : "Profili sil", ButtonKind::Danger, icons::kDelete, n > 0)) {
        if (profDeleteArmed_) {
            app_.deleteProfile(profSel_);
            profDeleteArmed_ = false;
        } else {
            profDeleteArmed_ = true;
        }
    }
    if (profDeleteArmed_ && n > 0) {
        TextStyle w;
        w.size = 12.5f;
        w.color = theme::kAccentHi;
        w.align = Align::Right;
        g_.text(list[profSel_].exe + " silinecek, geri alınamaz", {card.x + 430.0f, by, card.w - 650.0f, 42.0f}, w);
    }
    return card.bottom();
#else
    return r.y + 60.0f;
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// Telemetri
// ---------------------------------------------------------------------------------------------------------------

namespace {
constexpr double kRanges[] = {60.0, 300.0, 1800.0, 0.0};  // Telemetri: 1 min, 5 min, 30 min, all

std::string clock(double seconds) {
    const int s = static_cast<int>(seconds);
    char b[16];
    std::snprintf(b, sizeof(b), "%02d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    return b;
}

float percentile(std::vector<float> v, double p) {
    if (v.empty()) return 0.0f;
    std::sort(v.begin(), v.end());
    const size_t i = static_cast<size_t>(std::clamp(p, 0.0, 1.0) * static_cast<double>(v.size() - 1) + 0.5);
    return v[i];
}
}  // namespace

void MainWindow::telemetryCard(const RectF& r, const std::string& title, const std::string& unit, Telemetry::Field main,
                               Telemetry::Field second, Rgb mainColor, float step, Telemetry::Field budget) {
    const double win = kRanges[telemetryRange_];
    ui_.card(r);
    TextStyle t;
    t.size = 12.5f;
    t.weight = 600;
    t.color = theme::kDim;
    g_.text(title, {r.x + 14.0f, r.y + 10.0f, r.w - 110.0f, 22.0f}, t);
    const Telemetry::Stat st = telemetry_.stat(main, win);
    TextStyle v;
    v.face = Face::Heading;
    v.size = 24.0f;
    v.weight = 600;
    v.color = mainColor == theme::kAccent ? theme::kAccent : theme::kText;
    v.align = Align::Right;
    TextStyle u;
    u.size = 11.5f;
    u.color = theme::kDim;
    const float uw = g_.measure(unit, u) + 4.0f;
    g_.text(fmt(step >= 10.0f ? "%.0f" : "%.1f", st.cur), {r.right() - 140.0f - uw, r.y + 6.0f, 126.0f, 30.0f}, v);
    g_.text(unit, {r.right() - 12.0f - uw, r.y + 14.0f, uw, 18.0f}, u);

    const std::vector<float> a = telemetry_.values(main, win);
    const std::vector<float> b = second ? telemetry_.values(second, win) : std::vector<float>();
    float mx = 0.0f;
    for (float x : a) mx = std::max(mx, x);
    for (float x : b) mx = std::max(mx, x);
    float budgetV = 0.0f;
    if (budget) {
        const Telemetry::Stat bs = telemetry_.stat(budget, win);
        budgetV = bs.cur;
        mx = std::max(mx, budgetV);
    }
    const float top = niceMax(std::max(mx, step * 0.5f), step);
    const RectF area{r.x + 40.0f, r.y + 44.0f, r.w - 52.0f, r.h - 44.0f - 60.0f};
    TextStyle ax;
    ax.size = 10.5f;
    ax.color = theme::kMuted;
    ax.align = Align::Right;
    for (int i = 0; i <= 2; ++i) {
        const float yy = area.bottom() - area.h * i / 2.0f;
        g_.line(area.x, yy, area.right(), yy, theme::kBorder, 1.0f, i == 0 ? 1.0f : 0.6f);
        g_.text(fmt("%.0f", top * i / 2.0f), {r.x + 2.0f, yy - 8.0f, 32.0f, 16.0f}, ax);
    }
    if (budgetV > 0.0f) {
        const float yy = area.bottom() - area.h * budgetV / top;
        g_.line(area.x, yy, area.right(), yy, theme::kWarn, 1.0f, 0.75f);
    }
    const int cap = win > 0 ? static_cast<int>(win) : std::max(2, static_cast<int>(a.size()));
    g_.pushClip(area.inset(-2.0f));
    if (!b.empty()) g_.chart(b, cap, area, top, second == &TelemetrySample::worstMs ? theme::kWarn : 0x8A8A8A, 1.5f, false);
    g_.chart(a, cap, area, top, mainColor, 2.0f, true);
    g_.popClip();
    // Legend of the extra lines, then min / avg / max of the main line.
    TextStyle lg;
    lg.size = 11.0f;
    lg.color = theme::kDim;
    const std::string extra = second == &TelemetrySample::worstMs   ? "en uzun aralık"
                              : second == &TelemetrySample::displayMs ? "ekrana çıkış"
                              : budget                                ? "bütçe (oyunun kare süresi)"
                                                                      : "";
    if (!extra.empty()) {
        const Rgb ec = second == &TelemetrySample::worstMs || budget ? theme::kWarn : 0x8A8A8A;
        g_.fillRound({r.x + 14.0f, r.bottom() - 47.0f, 10.0f, 3.0f}, 1.5f, ec);
        g_.text(extra, {r.x + 30.0f, r.bottom() - 56.0f, r.w - 44.0f, 20.0f}, lg);
    }
    g_.fill({r.x + 1.0f, r.bottom() - 32.0f, r.w - 2.0f, 1.0f}, theme::kBorder);
    TextStyle f;
    f.size = 11.5f;
    f.color = theme::kMuted;
    const char* nf = step >= 10.0f ? "%.0f" : "%.1f";
    g_.text("min " + fmt(nf, st.min) + "    ort " + fmt(nf, st.avg) + "    maks " + fmt(nf, st.max),
            {r.x + 14.0f, r.bottom() - 31.0f, r.w - 28.0f, 30.0f}, f);
}

float MainWindow::pageTelemetry(const RectF& r) {
    pageTitle(r, "Telemetri",
              "Oyun modu ölçümleri: saniyede bir örnek, son bir saat. Grafikler ve tablo seçili zaman aralığını gösterir.");
    float y = r.y + 78.0f;
#if defined(GARLYFG_HAS_LIVE)
    if (telemetry_.empty()) {
        const RectF c{r.x, y, r.w, 280.0f};
        ui_.card(c);
        g_.fillRound({c.x + c.w * 0.5f - 34.0f, c.y + 40.0f, 68.0f, 68.0f}, 34.0f, theme::kAccent, 0.12f);
        g_.icon(icons::kDemo, {c.x + c.w * 0.5f - 34.0f, c.y + 40.0f, 68.0f, 68.0f}, 28.0f, theme::kAccent);
        TextStyle h;
        h.face = Face::Heading;
        h.size = 18.0f;
        h.weight = 600;
        h.align = Align::Center;
        g_.text("Henüz ölçüm yok", {c.x, c.y + 124.0f, c.w, 28.0f}, h);
        TextStyle d;
        d.size = 13.0f;
        d.color = theme::kDim;
        d.align = Align::Center;
        g_.text("Oyun modu çalışınca FPS, kare süresi, GPU iş yükü, gecikme ve present süresi saniyede bir kaydedilir.",
                {c.x + 20.0f, c.y + 154.0f, c.w - 40.0f, 22.0f}, d);
        if (ui_.button("tel.go", {c.x + c.w * 0.5f - 110.0f, c.y + 196.0f, 220.0f, 42.0f}, "Oyun Modu'na git",
                       ButtonKind::Primary, icons::kGame))
            setPage(Page::Game);
        return c.bottom();
    }
    const double win = kRanges[telemetryRange_];
    const bool live = app_.liveRunning();

    // Toolbar: game, mode, session time, range, export, reset.
    const RectF tb{r.x, y, r.w, 66.0f};
    ui_.card(tb);
    const float pulse = live ? 0.55f + 0.45f * static_cast<float>(std::sin(nowSeconds() * 4.0)) : 1.0f;
    g_.circle(tb.x + 22.0f, tb.y + 24.0f, 5.0f, live ? theme::kAccent : theme::kMuted, pulse);
    TextStyle gn;
    gn.face = Face::Heading;
    gn.size = 16.0f;
    gn.weight = 600;
    const float rightW = 600.0f;
    g_.text(telemetry_.game(), {tb.x + 36.0f, tb.y + 10.0f, tb.w - rightW - 50.0f, 26.0f}, gn);
    TextStyle md;
    md.size = 12.0f;
    md.color = theme::kDim;
    g_.text((live ? std::string("Çalışıyor · ") : std::string("Durdu · ")) + telemetry_.mode(),
            {tb.x + 36.0f, tb.y + 36.0f, tb.w - rightW - 50.0f, 20.0f}, md);
    float x = tb.right() - 16.0f;
    x -= 92.0f;
    if (ui_.button("tel.reset", {x, tb.y + 16.0f, 92.0f, 34.0f}, "Sıfırla", ButtonKind::Ghost, icons::kDelete)) {
        telemetry_.reset();
        app_.log("Telemetri sıfırlandı.");
        return y;
    }
    x -= 108.0f;
    if (ui_.button("tel.csv", {x, tb.y + 16.0f, 100.0f, 34.0f}, "CSV", ButtonKind::Secondary, icons::kDownload)) {
        const std::string dir = diag::dataDir() + "/telemetri";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::time_t now = std::time(nullptr);
        char name[64];
        std::strftime(name, sizeof(name), "telemetri_%Y%m%d_%H%M%S.csv", std::localtime(&now));
        const std::string path = dir + "/" + name;
        if (telemetry_.exportCsv(path)) {
            app_.log("Telemetri kaydedildi: " + path);
            openPath(dir);
        } else {
            app_.log("HATA: telemetri yazılamadı: " + path);
        }
    }
    const std::vector<std::string> ranges = {"1 dk", "5 dk", "30 dk", "Tümü"};
    const float sw = ui_.segmentedWidth(ranges);
    x -= sw + 12.0f;
    telemetryRange_ = ui_.segmented("tel.range", {x, tb.y + 16.0f, sw, 34.0f}, ranges, telemetryRange_);
    TextStyle clk;
    clk.face = Face::Heading;
    clk.size = 20.0f;
    clk.weight = 600;
    clk.align = Align::Right;
    g_.text(clock(telemetry_.sessionSeconds()), {x - 150.0f, tb.y + 10.0f, 130.0f, 28.0f}, clk);
    TextStyle cl = caps();
    cl.align = Align::Right;
    g_.text("OTURUM", {x - 150.0f, tb.y + 38.0f, 130.0f, 16.0f}, cl);
    y = tb.bottom() + 16.0f;

    // Chart grid (3 x 2) and the sensor table.
    const float sideW = 380.0f, gap = 14.0f;
    const float gridW = r.w - sideW - 16.0f;
    const float cw = (gridW - 2 * gap) / 3.0f, ch = 222.0f;
    telemetryCard({r.x, y, cw, ch}, "Çıkış FPS", "FPS", &TelemetrySample::outFps, nullptr, theme::kAccent, 40.0f);
    telemetryCard({r.x + cw + gap, y, cw, ch}, "Oyun FPS", "FPS", &TelemetrySample::realFps, nullptr, 0x9C9C9C, 20.0f);
    telemetryCard({r.x + 2 * (cw + gap), y, cw, ch}, "Kare süresi", "ms", &TelemetrySample::frameMs,
                  &TelemetrySample::worstMs, theme::kAccent, 4.0f);
    const float y2 = y + ch + gap;
    telemetryCard({r.x, y2, cw, ch}, "GPU iş yükü", "ms", &TelemetrySample::workMs, nullptr, theme::kAccent, 4.0f,
                  &TelemetrySample::budgetMs);
    telemetryCard({r.x + cw + gap, y2, cw, ch}, "Gecikme", "ms", &TelemetrySample::latencyMs, &TelemetrySample::displayMs,
                  theme::kAccent, 8.0f);
    telemetryCard({r.x + 2 * (cw + gap), y2, cw, ch}, "Present", "ms", &TelemetrySample::presentMs, nullptr,
                  theme::kAccent, 2.0f);

    const RectF tbl{r.right() - sideW, y, sideW, 2 * ch + gap};
    ui_.card(tbl, "Sensörler", icons::kDemo);
    {
        const float c0 = tbl.x + 16.0f, cN = tbl.right() - 16.0f;
        const float colW = 54.0f;
        const float cx[4] = {cN - 3 * colW - 8.0f, cN - 2 * colW, cN - colW, cN};
        float ty = tbl.y + 46.0f;
        TextStyle hd = caps();
        hd.align = Align::Right;
        const char* heads[4] = {"ŞİMDİ", "MİN", "ORT", "MAKS"};
        g_.text("ÖLÇÜM", {c0, ty, 120.0f, 18.0f}, caps());
        for (int i = 0; i < 4; ++i) g_.text(heads[i], {cx[i] - colW, ty, colW, 18.0f}, hd);
        ty += 24.0f;
        g_.fill({tbl.x + 8.0f, ty - 3.0f, tbl.w - 16.0f, 1.0f}, theme::kBorder);
        struct Row {
            const char* group;
            const char* name;
            Telemetry::Field f;
            const char* fmt;
        };
        const Row rows[] = {
            {"KARE HIZI", "Çıkış FPS", &TelemetrySample::outFps, "%.1f"},
            {nullptr, "Gerçek FPS", &TelemetrySample::realFps, "%.1f"},
            {nullptr, "Kare oranı", &TelemetrySample::ratio, "%.2f"},
            {"GECİKME (MS)", "Gerçek kare → sunum", &TelemetrySample::latencyMs, "%.1f"},
            {nullptr, "Ekrana çıkış", &TelemetrySample::displayMs, "%.1f"},
            {nullptr, "Present", &TelemetrySample::presentMs, "%.2f"},
            {"GPU (MS)", "Hareket tahmini", &TelemetrySample::motionMs, "%.2f"},
            {nullptr, "Ara kare", &TelemetrySample::interpMs, "%.2f"},
            {nullptr, "İş yükü / gerçek kare", &TelemetrySample::workMs, "%.2f"},
            {"DİĞER", "En uzun aralık (ms)", &TelemetrySample::worstMs, "%.1f"},
            {nullptr, "Düzensiz aralık / sn", &TelemetrySample::uneven, "%.0f"},
            {nullptr, "VRAM (MB)", &TelemetrySample::vramMb, "%.0f"},
        };
        TextStyle nm;
        nm.size = 12.5f;
        TextStyle vl = nm;
        vl.align = Align::Right;
        vl.color = theme::kDim;
        int stripe = 0;
        for (const Row& row : rows) {
            if (row.group) {
                TextStyle g = caps();
                g.color = theme::kAccent;
                g_.text(row.group, {c0, ty + 4.0f, 200.0f, 18.0f}, g);
                ty += 24.0f;
            }
            if (stripe++ % 2) g_.fill({tbl.x + 8.0f, ty, tbl.w - 16.0f, 24.0f}, 0xFFFFFF, 0.018f);
            const Telemetry::Stat s = telemetry_.stat(row.f, win);
            g_.text(row.name, {c0, ty, cx[0] - colW - c0 - 4.0f, 24.0f}, nm);
            const float vals[4] = {s.cur, s.min, s.avg, s.max};
            for (int i = 0; i < 4; ++i) {
                TextStyle vs = vl;
                if (i == 0) {
                    vs.color = row.f == &TelemetrySample::outFps ? theme::kAccent : theme::kWhite;
                    vs.weight = 600;
                }
                g_.text(fmt(row.fmt, vals[i]), {cx[i] - colW - 4.0f, ty, colW + 4.0f, 24.0f}, vs);
            }
            ty += 24.0f;
        }
    }
    y = y2 + ch + 16.0f;

    // Output FPS distribution + session timeline.
    const float dw = (r.w - 16.0f) * 0.42f;
    const RectF dc{r.x, y, dw, 200.0f};
    ui_.card(dc, "Çıkış FPS dağılımı", icons::kChart);
    {
        const std::vector<float> v = telemetry_.values(&TelemetrySample::outFps, win);
        const float lo = v.empty() ? 0.0f : *std::min_element(v.begin(), v.end());
        const float hi = v.empty() ? 1.0f : *std::max_element(v.begin(), v.end());
        const int nb = 24;
        std::vector<int> bins(nb, 0);
        const float span = std::max(1.0f, hi - lo);
        for (float x0 : v) bins[std::min(nb - 1, static_cast<int>((x0 - lo) / span * nb))]++;
        const int peak = std::max(1, *std::max_element(bins.begin(), bins.end()));
        const float med = percentile(v, 0.5);
        const RectF ha{dc.x + 16.0f, dc.y + 46.0f, dc.w * 0.58f, dc.h - 46.0f - 34.0f};
        const float bw = ha.w / nb;
        for (int i = 0; i < nb; ++i) {
            const float h = ha.h * bins[i] / peak;
            const float mid = lo + span * (i + 0.5f) / nb;
            const bool isMed = std::fabs(mid - med) <= span / nb * 0.5f;
            g_.fillRound({ha.x + i * bw + 1.0f, ha.bottom() - h, bw - 2.0f, h}, 1.5f,
                         isMed ? theme::kAccent : (mid < percentile(v, 0.05) ? theme::kWarn : 0x5A5A5A));
        }
        TextStyle ax;
        ax.size = 10.5f;
        ax.color = theme::kMuted;
        g_.text(fmt("%.0f", lo), {ha.x, ha.bottom() + 4.0f, 60.0f, 16.0f}, ax);
        ax.align = Align::Right;
        g_.text(fmt("%.0f FPS", hi), {ha.right() - 80.0f, ha.bottom() + 4.0f, 80.0f, 16.0f}, ax);
        const float sx = ha.right() + 20.0f;
        const struct {
            const char* label;
            float value;
        } ps[] = {{"MEDYAN", med}, {"%5 DÜŞÜK", percentile(v, 0.05)}, {"%1 DÜŞÜK", percentile(v, 0.01)}};
        float sy = dc.y + 46.0f;
        for (const auto& p : ps) {
            g_.text(p.label, {sx, sy, dc.right() - sx - 12.0f, 16.0f}, caps());
            TextStyle pv;
            pv.face = Face::Heading;
            pv.size = 19.0f;
            pv.weight = 600;
            g_.text(fmt("%.0f", p.value), {sx, sy + 15.0f, dc.right() - sx - 12.0f, 26.0f}, pv);
            sy += 44.0f;
        }
    }
    const RectF sc{dc.right() + 16.0f, y, r.w - dw - 16.0f, 200.0f};
    ui_.card(sc, "Oturum", icons::kLog);
    {
        // Timeline of the last hour of samples: game mode sessions + events.
        const auto& smp = telemetry_.samples();
        const double t0 = smp.front().t, t1 = std::max(smp.back().t, t0 + 1.0);
        const RectF tl{sc.x + 16.0f, sc.y + 50.0f, sc.w - 32.0f, 26.0f};
        g_.fillRound(tl, 4.0f, theme::kInput);
        for (const auto& s : telemetry_.sessions()) {
            const float a = tl.x + tl.w * static_cast<float>((std::max(s.start, t0) - t0) / (t1 - t0));
            const float b = tl.x + tl.w * static_cast<float>((s.end - t0) / (t1 - t0));
            g_.fillRound({a, tl.y, std::max(3.0f, b - a), tl.h}, 4.0f, theme::kAccent, 0.85f);
        }
        for (const auto& e : telemetry_.events()) {
            if (e.t < t0 || e.kind == 0) continue;
            const float ex = tl.x + tl.w * static_cast<float>((e.t - t0) / (t1 - t0));
            g_.fill({ex - 1.0f, tl.y - 3.0f, 2.0f, tl.h + 6.0f},
                    e.kind == 1 ? theme::kWarn : (e.kind == 3 ? theme::kBad : theme::kWhite));
        }
        TextStyle ax;
        ax.size = 10.5f;
        ax.color = theme::kMuted;
        g_.text("-" + clock(t1 - t0), {tl.x, tl.bottom() + 4.0f, 100.0f, 16.0f}, ax);
        ax.align = Align::Right;
        g_.text("şimdi", {tl.right() - 60.0f, tl.bottom() + 4.0f, 60.0f, 16.0f}, ax);
        // Totals and the last events.
        float ey = tl.bottom() + 28.0f;
        TextStyle tt;
        tt.size = 12.5f;
        tt.color = theme::kDim;
        g_.text(std::to_string(telemetry_.realFrames()) + " gerçek · " + std::to_string(telemetry_.generatedFrames()) +
                    " üretilmiş · " + std::to_string(telemetry_.droppedCaptures()) + " atlanan kare",
                {sc.x + 16.0f, ey, sc.w - 32.0f, 20.0f}, tt);
        ey += 26.0f;
        const auto& ev = telemetry_.events();
        TextStyle et;
        et.size = 12.0f;
        TextStyle tm;
        tm.size = 11.5f;
        tm.color = theme::kMuted;
        tm.align = Align::Right;
        for (size_t i = ev.size(), shown = 0; i-- > 0 && shown < 3; ++shown) {
            const Rgb c = ev[i].kind == 1 ? theme::kWarn : ev[i].kind == 3 ? theme::kBad : ev[i].kind == 0 ? theme::kAccent
                                                                                                         : theme::kDim;
            g_.circle(sc.x + 21.0f, ey + 10.0f, 3.5f, c);
            g_.text(ev[i].text, {sc.x + 32.0f, ey, sc.w - 160.0f, 20.0f}, et);
            g_.text("-" + clock(t1 - ev[i].t), {sc.right() - 120.0f, ey, 104.0f, 20.0f}, tm);
            ey += 21.0f;
        }
    }
    return dc.bottom();
#else
    return y;
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// Sistem
// ---------------------------------------------------------------------------------------------------------------

float MainWindow::pageSystem(const RectF& r) {
    pageTitle(r, "Sistem", "Bilgisayarın parçaları, GarlyFG için önerilen Windows / sürücü ayarları ve tanı araçları.");
    if (!inventoryRead_) {
        inventory_ = app::querySystemInventory();
        inventoryRead_ = true;
    }
    const app::SystemInventory& inv = inventory_;
    float y = r.y + 78.0f;
    TextStyle sec;
    sec.face = Face::Heading;
    sec.size = 15.0f;
    sec.weight = 600;
    g_.text("Donanım", {r.x, y, r.w, 26.0f}, sec);
    if (ui_.button("sys.inv", {r.right() - 96.0f, y - 2.0f, 96.0f, 30.0f}, "Yenile", ButtonKind::Ghost, icons::kRefresh)) {
        inventory_ = app::querySystemInventory();
        app_.log("Sistem bilgileri yenilendi.");
    }
    y += 38.0f;

    struct HwCard {
        wchar_t icon;
        std::string category, title, badge;
        Rgb badgeColor = theme::kGood;
        std::vector<std::pair<std::string, std::string>> props;
    };
    std::vector<HwCard> cards;
    auto gb = [](uint64_t b) {
        return b >= (1ull << 40) ? fmt("%.2f TB", static_cast<double>(b) / static_cast<double>(1ull << 40))
                                 : app::formatBytes(b);
    };
    {
        HwCard c{icons::kCpu, "İŞLEMCİ", inv.cpu.name.empty() ? std::string("?") : inv.cpu.name, "", theme::kGood, {}};
        const std::string vendor = inv.cpu.vendor == "AuthenticAMD" ? "AMD"
                                   : inv.cpu.vendor == "GenuineIntel" ? "Intel" : inv.cpu.vendor;
        c.props.push_back({"Çekirdek / iş parçacığı", std::to_string(inv.cpu.cores) + " / " + std::to_string(inv.cpu.threads)});
        if (inv.cpu.mhz > 0) c.props.push_back({"Temel hız", std::to_string(inv.cpu.mhz) + " MHz"});
        if (!vendor.empty()) c.props.push_back({"Üretici", vendor});
        cards.push_back(c);
    }
    for (size_t i = 0; i < inv.gpus.size(); ++i) {
        const auto& g = inv.gpus[i];
        HwCard c{icons::kGraphicsCard, inv.gpus.size() > 1 ? "EKRAN KARTI " + std::to_string(i + 1) : "EKRAN KARTI", g.name,
                 "", theme::kGood, {}};
        c.props.push_back({"Video belleği", g.vram ? gb(g.vram) : std::string("paylaşımlı")});
        if (!g.driver.empty()) c.props.push_back({"Sürücü", g.driver});
        for (const auto& a : app_.adapters())
            if (a.name == g.name) {
                c.badge = a.computeCapable ? "FRAME GEN UYUMLU" : "UYUMSUZ";
                c.badgeColor = a.computeCapable ? theme::kGood : theme::kBad;
                c.props.push_back({"DirectX", "Feature Level " + (a.maxFeatureLevel.empty() ? std::string("?") : a.maxFeatureLevel)});
            }
        if (!g.vendor.empty()) c.props.push_back({"Üretici", g.vendor});
        cards.push_back(c);
    }
    {
        const auto& m = inv.memory;
        std::string title = gb(m.total);
        if (!m.modules.empty()) {
            uint64_t sum = 0;
            for (const auto& mod : m.modules) sum += mod.size;
            title = gb(sum);
            if (!m.modules[0].type.empty()) title += " " + m.modules[0].type;
            const int sp = m.modules[0].configured > 0 ? m.modules[0].configured : m.modules[0].speed;
            if (sp > 0) title += " · " + std::to_string(sp) + " MT/s";
        }
        HwCard c{icons::kMemory, "BELLEK", title, "", theme::kGood, {}};
        if (m.total) {
            const uint64_t used = m.total - m.available;
            c.props.push_back({"Kullanılan", gb(used) + " / " + gb(m.total) +
                                                 fmt(" (%%%.0f)", 100.0 * static_cast<double>(used) / static_cast<double>(m.total))});
        }
        for (const auto& mod : m.modules) {
            std::string v = gb(mod.size);
            if (!mod.maker.empty() && mod.maker != "Unknown") v += " · " + mod.maker;
            if (!mod.part.empty()) v += " " + mod.part;
            if (mod.speed > 0) v += " · " + std::to_string(mod.speed) + " MT/s";
            c.props.push_back({mod.slot.empty() ? std::string("Modül") : mod.slot, v});
        }
        cards.push_back(c);
    }
    {
        const auto& b = inv.board;
        HwCard c{icons::kBoard, "ANAKART", b.maker.empty() && b.product.empty() ? std::string("?") : b.maker + " " + b.product,
                 "", theme::kGood, {}};
        if (!b.biosVersion.empty()) c.props.push_back({"BIOS", (b.biosVendor.empty() ? "" : b.biosVendor + " ") + b.biosVersion});
        if (!b.biosDate.empty()) c.props.push_back({"BIOS tarihi", b.biosDate});
        cards.push_back(c);
    }
    {
        uint64_t total = 0;
        for (const auto& d : inv.disks) total += d.size;
        HwCard c{icons::kDisk, "DEPOLAMA",
                 std::to_string(inv.disks.size()) + " disk · " + gb(total), "", theme::kGood, {}};
        for (const auto& d : inv.disks) {
            std::string v = gb(d.size);
            if (!d.bus.empty()) v += " · " + d.bus;
            if (d.kind >= 0) v += d.kind ? " SSD" : " HDD";
            c.props.push_back({d.model.empty() ? std::string("Disk") : d.model, v});
        }
        cards.push_back(c);
    }
    {
        HwCard c{icons::kMonitor, inv.monitors.size() > 1 ? "MONİTÖRLER" : "MONİTÖR",
                 inv.monitors.empty() ? std::string("?") : inv.monitors[0].name, "", theme::kGood, {}};
        for (const auto& mon : inv.monitors)
            c.props.push_back({mon.name + (mon.primary ? " (ana)" : ""),
                               std::to_string(mon.width) + "×" + std::to_string(mon.height) + fmt(" · %.0f Hz", mon.hz)});
        cards.push_back(c);
    }
    {
        HwCard c{icons::kWindows, "İŞLETİM SİSTEMİ", inv.os.name.empty() ? std::string("Windows") : inv.os.name, "",
                 theme::kGood, {}};
        if (!inv.os.version.empty()) c.props.push_back({"Sürüm", inv.os.version});
        if (!inv.os.build.empty()) c.props.push_back({"Derleme", inv.os.build});
#if defined(GARLYFG_HAS_LIVE)
        const SystemHints& h = app_.hints();
        c.props.push_back({"GPU zamanlama (HAGS)", h.hags < 0 ? "bilinmiyor" : (h.hags ? "açık" : "kapalı")});
        c.props.push_back({"HDR / VRR", std::string(h.hdr ? "HDR açık" : "HDR kapalı") + (h.tearing ? " · VRR destekli" : "")});
#endif
        cards.push_back(c);
    }

    // Two columns, each card goes into the shorter one.
    const float colW = (r.w - 16.0f) * 0.5f;
    float colY[2] = {y, y};
    TextStyle cat = caps();
    TextStyle title;
    title.size = 15.0f;
    title.weight = 600;
    TextStyle pk;
    pk.size = 12.5f;
    pk.color = theme::kMuted;
    TextStyle pv;
    pv.size = 12.5f;
    for (const HwCard& c : cards) {
        const int col = colY[1] < colY[0] ? 1 : 0;
        const float h = 78.0f + c.props.size() * 25.0f + (c.props.empty() ? 0.0f : 10.0f);
        const RectF cr{r.x + col * (colW + 16.0f), colY[col], colW, h};
        ui_.card(cr);
        g_.fillRound({cr.x + 16.0f, cr.y + 16.0f, 46.0f, 46.0f}, 6.0f, theme::kAccent, 0.12f);
        g_.icon(c.icon, {cr.x + 16.0f, cr.y + 16.0f, 46.0f, 46.0f}, 20.0f, theme::kAccent);
        g_.text(c.category, {cr.x + 76.0f, cr.y + 16.0f, cr.w - 92.0f, 18.0f}, cat);
        float bw = 0;
        if (!c.badge.empty()) {
            TextStyle bs;
            bs.size = 11.0f;
            bs.weight = 700;
            bw = g_.measure(c.badge, bs) + 14.0f;
            ui_.badge(cr.right() - bw - 16.0f, cr.y + 14.0f, c.badge, c.badgeColor == theme::kGood ? 0x0E3A24 : 0x3A0A12,
                      c.badgeColor);
        }
        g_.text(c.title, {cr.x + 76.0f, cr.y + 36.0f, cr.w - 92.0f, 24.0f}, title);
        float py = cr.y + 74.0f;
        const float keyW = std::min(200.0f, cr.w * 0.42f);
        for (size_t i = 0; i < c.props.size(); ++i) {
            if (i == 0) g_.fill({cr.x + 16.0f, py - 6.0f, cr.w - 32.0f, 1.0f}, theme::kBorder);
            g_.text(c.props[i].first, {cr.x + 18.0f, py, keyW - 8.0f, 24.0f}, pk);
            g_.text(c.props[i].second, {cr.x + 18.0f + keyW, py, cr.w - keyW - 36.0f, 24.0f}, pv);
            py += 25.0f;
        }
        colY[col] += h + 16.0f;
    }
    y = std::max(colY[0], colY[1]) + 6.0f;

#if defined(GARLYFG_HAS_LIVE)
    const SystemHints& h = app_.hints();
    struct Hint {
        int state;  // 1 ok, 0 info, -1 needs attention
        std::string text, sub;
    };
    std::vector<Hint> hints;
    hints.push_back({0, txt::kEkranKarti2 + (h.displayGpu.empty() ? std::string("?") : h.displayGpu) +
                            fmt(" · ekran %.0f Hz", h.refreshHz) + (h.hdr ? txt::kHdrAcik : ""),
                     ""});
    if (h.nvidia) hints.push_back({0, txt::k1NvidiaDenetimMasasi, txt::kAciksaGarlyfgNinOverlay});
    else hints.push_back({0, txt::k1SurucunuzdeArkaPlan, ""});
    hints.push_back({h.hags == 1 ? 1 : (h.hags == 0 ? -1 : 0),
                     std::string(txt::k2DonanimHizlandirmaliGpu) +
                         (h.hags < 0 ? "bilinmiyor" : (h.hags ? txt::kAcik4 : txt::kKapaliAyarlarEkranGrafik)),
                     ""});
    if (h.refreshHz > 1)
        hints.push_back({0, txt::k3OyundaKareHizi + fmt("%.0f", h.refreshHz / 2) + txt::k3xIcin +
                                fmt("%.0f", h.refreshHz / 3) + txt::k4xIcin + fmt("%.0f", h.refreshHz / 4) + " FPS.",
                         txt::kEkranaUyarlaCarpanindaSinir});
    hints.push_back({0, txt::k4OyunuPencereliVeya, ""});
    if (h.tearing)
        hints.push_back({h.windowedVrr == 1 ? 1 : 0,
                         std::string(txt::kVrrGSyncFreesync) +
                             (h.windowedVrr < 0 ? "bilinmiyor" : (h.windowedVrr ? txt::kAcik2 : txt::kKapali2)) +
                             txt::kEkranaUyarlaEnYuksek,
                         ""});
    hints.push_back({0, "5) Oyun modu çalışırken \"Bu oyunda otomatik başlat\": oyun öne gelince GarlyFG kendiliğinden başlar.",
                     txt::kHerOyununAyarlariAyri});
    // Measure first: the card is drawn under the rows.
    const float tw = r.w - 90.0f;
    TextStyle ht;
    ht.size = 13.5f;
    ht.wrap = true;
    ht.vcenter = false;
    TextStyle hs = ht;
    hs.size = 12.5f;
    hs.color = theme::kDim;
    float total = 56.0f;
    std::vector<float> heights;
    for (auto& hi : hints) {
        auto trim = [](std::string s) {
            while (!s.empty() && s.front() == ' ') s.erase(s.begin());
            return s;
        };
        hi.sub = trim(hi.sub);
        const float hh = g_.measureHeight(hi.text, tw, ht) + (hi.sub.empty() ? 0.0f : g_.measureHeight(hi.sub, tw, hs) + 4.0f) + 16.0f;
        heights.push_back(std::max(36.0f, hh));
        total += heights.back();
    }
    const RectF hc{r.x, y, r.w, total + 10.0f};
    ui_.card(hc, "Kurulum önerileri", icons::kInfo);
    if (ui_.button("sys.refresh", {hc.right() - 112.0f, hc.y + 10.0f, 96.0f, 30.0f}, "Yenile", ButtonKind::Ghost,
                   icons::kRefresh))
        app_.refreshHints();
    float yy = hc.y + 52.0f;
    for (size_t i = 0; i < hints.size(); ++i) {
        const Hint& hi = hints[i];
        const wchar_t ic = hi.state > 0 ? icons::kCheck : (hi.state < 0 ? icons::kWarning : icons::kInfo);
        const Rgb c = hi.state > 0 ? theme::kGood : (hi.state < 0 ? theme::kWarn : theme::kMuted);
        g_.icon(ic, {hc.x + 20.0f, yy + 2.0f, 22.0f, 20.0f}, 14.0f, c);
        ht.color = hi.state < 0 ? theme::kWarn : theme::kText;
        const float th = g_.measureHeight(hi.text, tw, ht);
        g_.text(hi.text, {hc.x + 56.0f, yy, tw, th + 2.0f}, ht);
        if (!hi.sub.empty()) g_.text(hi.sub, {hc.x + 56.0f, yy + th + 4.0f, tw, 200.0f}, hs);
        yy += heights[i];
        if (i + 1 < hints.size()) g_.fill({hc.x + 56.0f, yy - 8.0f, hc.w - 74.0f, 1.0f}, theme::kBorder, 0.7f);
    }
    y = hc.bottom() + kGap;
#endif

    // Tools
    const RectF tc{r.x, y, r.w, 112.0f};
    ui_.card(tc, "Sorun giderme", icons::kWarning);
    if (ui_.button("sys.diag", {tc.x + 18.0f, tc.y + 52.0f, 220.0f, 40.0f}, "Tanı raporu oluştur", ButtonKind::Secondary,
                   icons::kSave)) {
        const std::string path = diag::writeReport();
        if (path.empty()) {
            app_.log("HATA: tanı raporu yazılamadı");
        } else {
            app_.log("Tanı raporu: " + path);
            lastDiag_ = path;
            openPath(diag::dataDir());
        }
    }
    if (ui_.button("sys.data", {tc.x + 250.0f, tc.y + 52.0f, 200.0f, 40.0f}, "Veri klasörünü aç", ButtonKind::Secondary,
                   icons::kFolder))
        openPath(diag::dataDir());
    TextStyle d;
    d.size = 12.5f;
    d.color = theme::kDim;
    d.wrap = true;
    g_.text(lastDiag_.empty() ? "Sorun bildirirken tanı raporunu ve günlüğü ekleyin (sürüm, GPU, ayarlar, son olaylar)."
                              : "Son rapor: " + lastDiag_,
            {tc.x + 470.0f, tc.y + 50.0f, tc.w - 490.0f, 44.0f}, d);
    return tc.bottom();
}

// ---------------------------------------------------------------------------------------------------------------
// Günlük
// ---------------------------------------------------------------------------------------------------------------

float MainWindow::pageLog(const RectF& r) {
    const std::string logPath = diag::dataDir() + "/garlyfg.log";
    pageTitle(r, "Günlük", "Son 500 olay · " + logPath);
    const RectF card{r.x, r.y + 78.0f, r.w, std::max(420.0f, r.h - 78.0f)};
    ui_.card(card, "Olaylar", icons::kLog);
    if (ui_.button("log.file", {card.right() - 132.0f, card.y + 10.0f, 116.0f, 30.0f}, "Dosyayı aç", ButtonKind::Ghost,
                   icons::kLog))
        openPath(logPath);
    if (ui_.button("log.folder", {card.right() - 272.0f, card.y + 10.0f, 132.0f, 30.0f}, "Klasörü aç", ButtonKind::Ghost,
                   icons::kFolder))
        openPath(diag::dataDir());
    const auto lines = app_.logLines(500);
    if (lines.size() != lastLogCount_) {
        lastLogCount_ = lines.size();
        ui_.scrollToEnd("scroll.log");
    }
    const RectF list{card.x + 8.0f, card.y + 50.0f, card.w - 16.0f, card.h - 58.0f};
    const float off = ui_.beginScroll("scroll.log", list);
    float y = list.y - off;
    TextStyle t;
    t.face = Face::Mono;
    t.size = 12.5f;
    for (size_t i = 0; i < lines.size(); ++i) {
        const RectF row{list.x, y, list.w - 10.0f, 26.0f};
        if (row.bottom() >= list.y && row.y <= list.bottom()) {
            if (i % 2) g_.fill(row, theme::kCardHi);
            const Rgb c = logLineColor(lines[i]);
            t.color = c == theme::kDim ? theme::kText : c;
            g_.text(lines[i], {row.x + 12.0f, row.y, row.w - 24.0f, row.h}, t);
        }
        y += 26.0f;
    }
    ui_.endScroll(y + off - list.y + 8.0f);
    return card.bottom();
}

}  // namespace gfg::gui
