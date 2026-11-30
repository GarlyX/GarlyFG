// Page contents of the main window.
#include "gui/main_window.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

#include "diagnostics.hpp"
#include "texts.hpp"

namespace gfg::gui {

using app::fmt;
namespace txt = app::txt;
using app::DemoRunner;
using app::DemoStats;
using app::PreviewFrame;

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
        g_.text(w.process + "  ·  " + std::to_string(w.width) + "×" + std::to_string(w.height),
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
    g_.text("Oyundayken Ctrl+Alt+G ile o anda öndeki oyuna Frame Gen uygulanır; GarlyFG'ye geçmeniz gerekmez. "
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

    // Graphs
    const float gw = (r.w - 16.0f) * 0.5f;
    float fpsMax = static_cast<float>(std::max({s.refreshHz, s.targetFps, s.captureFps * ratio}));
    for (float v : outFps_) fpsMax = std::max(fpsMax, v);
    graph({r.x, y, gw, 240.0f}, "Kare hızı", {&realFps_, &outFps_}, {0x8A8A8A, theme::kAccent}, {"Gerçek", "Çıkış"},
          niceMax(fpsMax, 40.0f), "FPS");
    const float budget = s.captureFps > 0 ? static_cast<float>(1000.0 / s.captureFps) : 0.0f;
    float workMax = budget;
    for (float v : workMs_) workMax = std::max(workMax, v);
    graph({r.x + gw + 16.0f, y, gw, 240.0f}, "GPU iş yükü / gerçek kare", {&workMs_}, {theme::kAccent}, {"İş"},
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
              "Değişiklikler anında kaydedilir; oyun modu çalışıyorsa yeni ayarlarla yeniden başlatılır.");
    float y = r.y + 78.0f;
    std::vector<int> basic = {app::kMultiplier};
    if (app_.adaptiveMode()) basic.push_back(app::kTarget);
    for (int o : {app::kQuality, app::kFlow, app::kLatency, app::kCounter, app::kSceneDetect, app::kAdapter})
        basic.push_back(o);
    const std::vector<int> adv = {app::kBackend,  app::kCaptureApi, app::kHud,       app::kFallback,
                                  app::kCounterPos, app::kPower,    app::kNeural};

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
        g_.text("Backend, yakalama yöntemi, HUD koruma, hızlı hareket fallback, sayaç konumu, güç tasarrufu, nöral "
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
// Demo ve Test
// ---------------------------------------------------------------------------------------------------------------

float MainWindow::pageDemo(const RectF& r) {
    pageTitle(r, "Demo ve Test",
              "Sentetik test sahnesinde Frame Gen'i izleyin; benchmark ve kalite testi sonuçları Günlük'e yazılır.");
    const float y0 = r.y + 78.0f;
    const float rightW = 340.0f;
    const float leftW = r.w - rightW - kGap;
    DemoRunner& demo = app_.demo();
    const bool running = demo.running();
    const app::DemoConfig cfg = running ? demo.config() : app_.currentConfig();

    // Preview
    const float imgAreaW = leftW - 36.0f;
    const float imgAreaH = std::round(imgAreaW * 9.0f / 16.0f);
    const RectF prev{r.x, y0, leftW, 50.0f + imgAreaH + 76.0f};
    ui_.card(prev, "Önizleme", icons::kDemo);
    const RectF area{prev.x + 18.0f, prev.y + 48.0f, imgAreaW, imgAreaH};
    g_.fillRound(area, 4.0f, 0x050505);
    float iw = area.w, ih = iw * cfg.height / std::max(1, cfg.width);
    if (ih > area.h) {
        ih = area.h;
        iw = ih * cfg.width / std::max(1, cfg.height);
    }
    const RectF img{area.x + (area.w - iw) * 0.5f, area.y + (area.h - ih) * 0.5f, iw, ih};
    const float sc = g_.scale();
    app_.setPreviewSize(std::min(960, static_cast<int>(iw * sc)), std::min(540, static_cast<int>(ih * sc)));
    const PreviewFrame& f = app_.previewFrame();
    if (running && !f.image.empty()) {
        g_.image(f.image, img);
        float bw = 0;
        if (f.generated)
            ui_.badge(img.x + 10.0f, img.y + 10.0f,
                      "ÜRETİLMİŞ KARE " + std::to_string(f.subIndex) + "/" + std::to_string(f.multiplier),
                      theme::kAccent, theme::kWhite, &bw);
        else
            ui_.badge(img.x + 10.0f, img.y + 10.0f, "GERÇEK KARE #" + std::to_string(f.realIndex), 0x1E8C50,
                      theme::kWhite, &bw);
        TextStyle q;
        q.size = 12.0f;
        q.color = theme::kText;
        q.align = Align::Right;
        g_.fillRound({img.right() - 130.0f, img.y + 10.0f, 120.0f, 20.0f}, 3.0f, 0x000000, 0.55f);
        g_.text("kuyruk " + std::to_string(demo.queued()), {img.right() - 126.0f, img.y + 10.0f, 108.0f, 20.0f}, q);
    } else {
        TextStyle m;
        m.size = 14.0f;
        m.color = theme::kMuted;
        m.align = Align::Center;
        g_.text(running ? txt::kKarelerHazirlaniyor : "Demo çalışmıyor", {area.x, area.y + area.h * 0.5f - 46.0f, area.w, 24.0f},
                m);
        if (!running && ui_.button("demo.startc", {area.x + area.w * 0.5f - 110.0f, area.y + area.h * 0.5f - 8.0f, 220.0f,
                                                   44.0f},
                                   "DEMOYU BAŞLAT", ButtonKind::Primary, icons::kPlay, !app_.liveRunning()))
            app_.toggleDemo();
    }
    // Controls under the preview
    const float cy = area.bottom() + 16.0f;
    if (ui_.button("demo.toggle", {prev.x + 18.0f, cy, 150.0f, 40.0f}, running ? "Durdur" : "Başlat",
                   running ? ButtonKind::Secondary : ButtonKind::Primary, running ? icons::kStop : icons::kPlay,
                   running || !app_.liveRunning()))
        app_.toggleDemo();
    if (ui_.button("demo.pause", {prev.x + 178.0f, cy, 130.0f, 40.0f}, app_.paused() ? "Devam" : "Duraklat",
                   ButtonKind::Secondary, app_.paused() ? icons::kPlay : icons::kPause, running))
        app_.togglePause();
    {
        const app::Option& o = app_.options()[app::kSlowmo];
        TextStyle t;
        t.size = 12.5f;
        t.color = theme::kDim;
        t.align = Align::Right;
        const float sw = ui_.segmentedWidth(o.values);
        g_.text("Ağır çekim", {prev.right() - 18.0f - sw - 110.0f, cy, 100.0f, 40.0f}, t);
        const int next = ui_.segmented("demo.slowmo", {prev.right() - 18.0f - sw, cy + 3.0f, sw, 34.0f}, o.values, o.index);
        if (next != o.index) app_.setOption(app::kSlowmo, next);
    }

    // Statistics + history under the preview
    const DemoStats st = demo.stats();
    float y = prev.bottom() + kGap;
    const double budget = 1000.0 / cfg.baseFps;
    const float statW = (leftW - 16.0f) * 0.5f;
    const RectF sc1{r.x, y, statW, 296.0f};
    ui_.card(sc1, "Performans", icons::kSpeed);
    float yy = sc1.y + 50.0f;
    const float kx = sc1.x + 18.0f, kw = sc1.w - 36.0f;
    const char* unit = st.gpuTimes ? " ms (GPU)" : " ms";
    kv(kx, yy, kw, "Backend", st.backendName.empty() ? "-" : st.backendName, theme::kAccent);
    kv(kx, yy, kw, "Cihaz", st.deviceName.empty() ? "-" : st.deviceName);
    kv(kx, yy, kw, "Hedef", fmt("%.0f", cfg.baseFps) + " → " + fmt("%.0f", cfg.baseFps * cfg.settings.multiplier) +
                               " FPS (" + std::to_string(cfg.settings.multiplier) + "x)");
    kv(kx, yy, kw, "Hareket", fmt("%.2f", st.motionMs) + unit);
    kv(kx, yy, kw, "Ara kare", fmt("%.2f", st.genMsPerFrame) + unit + " / kare");
    kv(kx, yy, kw, "Toplam", fmt("%.2f", st.submitMs) + " ms (okuma " + fmt("%.2f", st.readbackMs) + ")");
    kv(kx, yy, kw, "Efektif FPS", running ? fmt("%.1f", app_.effectiveFps()) : std::string("-"), theme::kAccent);
    kv(kx, yy, kw, "Sahne", "kesme " + std::to_string(st.sceneCuts) + " · tutarsız " + fmt("%.0f%%", st.inconsistent * 100.0));
    const float frac = static_cast<float>(st.submitMs / budget);
    TextStyle bl;
    bl.size = 13.0f;
    bl.color = theme::kMuted;
    g_.text("Bütçe", {kx, yy + 4.0f, 150.0f, 20.0f}, bl);
    ui_.gauge({kx + 150.0f, yy + 10.0f, kw - 240.0f, 8.0f}, frac,
              frac < 0.8f ? theme::kGood : (frac < 1.0f ? theme::kWarn : theme::kBad));
    TextStyle bv;
    bv.size = 12.5f;
    bv.color = theme::kDim;
    bv.align = Align::Right;
    g_.text(fmt("%.0f%%", frac * 100.0) + fmt(" / %.1f ms", budget), {kx + kw - 86.0f, yy + 4.0f, 86.0f, 20.0f}, bv);

    std::deque<float> hist;
    for (float v : app_.demoHistory()) hist.push_back(v);
    float hm = static_cast<float>(budget);
    for (float v : hist) hm = std::max(hm, v);
    hm = std::min(hm, static_cast<float>(budget) * 3.0f);  // start-up spikes do not flatten the graph
    graph({r.x + statW + 16.0f, y, statW, 296.0f}, "Süre geçmişi", {&hist}, {theme::kAccent}, {"Toplam"},
          niceMax(hm, 8.0f), "ms", static_cast<float>(budget));
    const float leftBottom = y + 296.0f;

    // Right column: demo settings and tests
    const RectF rs{r.right() - rightW, y0, rightW, 0};
    const std::vector<std::pair<const char*, int>> demoOpts = {
        {"SAHNE", app::kScene}, {"TEMEL FPS", app::kFps}, {"ÇÖZÜNÜRLÜK", app::kRes}, {"ÇARPAN", app::kMultiplier},
        {"KALİTE", app::kQuality}};
    const float dsH = 52.0f + 62.0f * demoOpts.size() + 6.0f;
    ui_.card({rs.x, rs.y, rightW, dsH}, "Demo ayarları", icons::kSettings);
    float dy = rs.y + 52.0f;
    for (const auto& [label, opt] : demoOpts) {
        g_.text(label, {rs.x + 18.0f, dy, rightW - 36.0f, 16.0f}, caps());
        const RectF ctl{rs.x + 18.0f, dy + 20.0f, rightW - 36.0f, 34.0f};
        const app::Option& o = app_.options()[opt];
        int next = o.index;
        if (o.values.size() <= 5 && ui_.segmentedWidth(o.values) <= ctl.w)
            next = ui_.segmented(std::string("demo.") + app::kOptKeys[opt], ctl, o.values, o.index);
        else
            next = ui_.combo(std::string("demo.") + app::kOptKeys[opt], ctl, o.values, o.index);
        if (next != o.index) app_.setOption(opt, next);
        dy += 62.0f;
    }
    const RectF tc{rs.x, rs.y + dsH + kGap, rightW, 232.0f};
    ui_.card(tc, "Testler", icons::kChart);
    const bool busy = app_.taskRunning();
    TextStyle td;
    td.size = 12.5f;
    td.color = theme::kDim;
    td.wrap = true;
    td.vcenter = false;
    if (ui_.button("test.bench", {tc.x + 18.0f, tc.y + 50.0f, tc.w - 36.0f, 40.0f}, "Benchmark", ButtonKind::Secondary,
                   icons::kSpeed, !busy))
        app_.runBenchmark();
    g_.text("1920×1080'de 2x / 3x / 4x hareket ve ara kare süreleri, en yüksek FPS.",
            {tc.x + 18.0f, tc.y + 96.0f, tc.w - 36.0f, 36.0f}, td);
    if (ui_.button("test.quality", {tc.x + 18.0f, tc.y + 136.0f, tc.w - 36.0f, 40.0f}, "Kalite testi",
                   ButtonKind::Secondary, icons::kCheck, !busy))
        app_.runQuality();
    g_.text(busy ? "Test çalışıyor…" : "Seçili sahnede PSNR / SSIM; naif karışımla karşılaştırma.",
            {tc.x + 18.0f, tc.y + 182.0f, tc.w - 36.0f, 36.0f}, td);
    if (busy) {
        TextStyle b = td;
        b.color = theme::kWarn;
        g_.text("Test çalışıyor…", {tc.x + 18.0f, tc.y + 182.0f, tc.w - 36.0f, 36.0f}, b);
    }
    return std::max(leftBottom, tc.bottom());
}

// ---------------------------------------------------------------------------------------------------------------
// Sistem
// ---------------------------------------------------------------------------------------------------------------

float MainWindow::pageSystem(const RectF& r) {
    pageTitle(r, "Sistem", "Ekran kartları ve GarlyFG için önerilen Windows / sürücü ayarları.");
    float y = r.y + 78.0f;
    TextStyle sec;
    sec.face = Face::Heading;
    sec.size = 15.0f;
    sec.weight = 600;
    g_.text("Ekran kartları", {r.x, y, r.w, 22.0f}, sec);
    y += 32.0f;
    const auto& ads = app_.adapters();
    if (ads.empty()) {
        TextStyle t;
        t.color = theme::kDim;
        g_.text(txt::kDxgiAdaptoruYokCpu, {r.x, y, r.w, 22.0f}, t);
        y += 34.0f;
    }
    const float cw = (r.w - 16.0f) * 0.5f;
    for (size_t i = 0; i < ads.size(); ++i) {
        const auto& a = ads[i];
        const RectF c{r.x + (i % 2) * (cw + 16.0f), y + (i / 2) * 108.0f, cw, 94.0f};
        ui_.card(c);
        g_.fillRound({c.x + 16.0f, c.y + 18.0f, 52.0f, 52.0f}, 6.0f, theme::kAccent, 0.12f);
        g_.icon(icons::kGpu, {c.x + 16.0f, c.y + 18.0f, 52.0f, 52.0f}, 22.0f, theme::kAccent);
        TextStyle n;
        n.size = 15.0f;
        n.weight = 600;
        g_.text(a.name, {c.x + 84.0f, c.y + 16.0f, c.w - 230.0f, 24.0f}, n);
        TextStyle d;
        d.size = 12.5f;
        d.color = theme::kDim;
        g_.text("#" + std::to_string(a.index) + " · " + a.vendorName + " · " + app::formatBytes(a.dedicatedVideoMemory) +
                    " · FL " + (a.maxFeatureLevel.empty() ? std::string("?") : a.maxFeatureLevel),
                {c.x + 84.0f, c.y + 42.0f, c.w - 100.0f, 20.0f}, d);
        float bw = 0;
        if (a.computeCapable)
            ui_.badge(c.right() - 140.0f, c.y + 18.0f, "DX11 COMPUTE", 0x0E3A24, theme::kGood, &bw);
        else
            ui_.badge(c.right() - 110.0f, c.y + 18.0f, "UYUMSUZ", 0x3A0A12, theme::kBad, &bw);
        if (i == 0) {
            TextStyle p;
            p.size = 11.5f;
            p.color = theme::kMuted;
            g_.text("Otomatik seçimde Frame Gen bu kartta çalışır", {c.x + 84.0f, c.y + 64.0f, c.w - 100.0f, 18.0f}, p);
        }
    }
    y += ((ads.size() + 1) / 2) * 108.0f + 12.0f;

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
