#include "app.hpp"
#include "texts.hpp"

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace gfg::app {

void App::draw(Canvas& c) {
        const int W = c.width(), H = c.height();
        c.clear(theme::kBg);
        drawTitle(c, W);
        const int leftW = std::min(44, std::max(36, W / 3));
        const int logH = std::max(5, std::min(8, H / 6));
        const int mainH = H - 2 - logH;
        const int setH = visibleOptCount() + 6;  // + 2 lines of help for the focused option
        drawSettings(c, 0, 1, leftW, setH);
        drawAdapters(c, 0, 1 + setH, leftW, mainH - setH);
        const int rx = leftW, rw = W - leftW;
        const int statsH = 13;
        const int prevH = std::max(6, mainH - statsH);
#if defined(GARLYFG_HAS_LIVE)
        if (wizard_) {
            drawWizard(c, rx, 1, rw, prevH);
            drawStats(c, rx, 1 + prevH, rw, mainH - prevH);
        } else if (picker_) {
            drawPicker(c, rx, 1, rw, prevH);
            drawStats(c, rx, 1 + prevH, rw, mainH - prevH);
        } else if (profiles_) {
            drawProfiles(c, rx, 1, rw, prevH);
            drawStats(c, rx, 1 + prevH, rw, mainH - prevH);
        } else if (live_.running()) {
            drawLive(c, rx, 1, rw, prevH);
            drawLiveStats(c, rx, 1 + prevH, rw, mainH - prevH);
        } else
#endif
        {
            drawPreview(c, rx, 1, rw, prevH);
            drawStats(c, rx, 1 + prevH, rw, mainH - prevH);
        }
        drawLog(c, 0, 1 + mainH, W, logH);
        drawHelp(c, H - 1, W);
    }

void App::drawTitle(Canvas& c, int W) {
        c.fill(0, 0, W, 1, theme::kTitleBg);
        int x = c.text(1, 0, "◆ GarlyFG", Color{255, 255, 255}, true) + 2;
        c.text(x, 0, "v" GARLYFG_VERSION_STRING "  ·  Evrensel Frame Generation  ·  Multi Frame Gen 2x-4x",
               Color{210, 245, 240});
        const bool run = demo_.running() || liveRunning();
        std::string status = taskBusy_ ? "◌ TEST ÇALIŞIYOR " : (run ? (paused_ ? "❚❚ DURAKLATILDI " : "● ÇALIŞIYOR ") : "○ BEKLEMEDE ");
        if (liveRunning()) status = "● OYUN MODU ";
        c.text(W - textWidth(status) - 1, 0, status, run ? Color{180, 255, 190} : Color{230, 230, 230}, true);
    }

void App::drawSettings(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, advanced_ ? "Ayarlar · gelişmiş" : "Ayarlar");
        for (int i = 0; i < visibleOptCount(); ++i) {
            const int yy = y + 1 + i;
            const bool sel = i == selected_;
            if (sel) c.fill(x + 1, yy, w - 2, 1, theme::kSelBg);
            c.text(x + 2, yy, sel ? "▸" : " ", theme::kAccent, true);
            c.text(x + 4, yy, options_[i].label, sel ? theme::kText : theme::kDim, sel);
            const std::string& v = options_[i].values[options_[i].index];
            const int vx = x + 18;
            c.text(vx, yy, "◂", sel ? theme::kAccent : theme::kBorder);
            c.text(vx + 2, yy, v, sel ? theme::kAccent : theme::kText, sel, w - 23);
            c.text(x + w - 3, yy, "▸", sel ? theme::kAccent : theme::kBorder);
        }
        {
            // Help for the focused option, word-wrapped over two lines.
            const std::string help = optionHelp(selected_);
            const int maxW = w - 4;
            std::string lines[2];
            int li = 0;
            size_t pos = 0;
            while (pos < help.size() && li < 2) {
                const size_t sp = help.find(' ', pos);
                const std::string word = help.substr(pos, sp == std::string::npos ? std::string::npos : sp - pos);
                const std::string cand = lines[li].empty() ? word : lines[li] + " " + word;
                if (textWidth(cand) > maxW && !lines[li].empty()) {
                    if (++li == 2) break;
                    lines[li] = word;
                } else {
                    lines[li] = cand;
                }
                pos = sp == std::string::npos ? help.size() : sp + 1;
            }
            c.text(x + 2, y + h - 4, lines[0], theme::kDim, false, maxW);
            c.text(x + 2, y + h - 3, lines[1], theme::kDim, false, maxW);
        }
        if (advanced_) {
            const DemoConfig cfg = currentConfig();
            const double outFps = cfg.baseFps * cfg.settings.multiplier;
            c.text(x + 2, y + h - 2, "Demo hedefi: " + fmt("%.0f", cfg.baseFps) + " → " + fmt("%.0f", outFps) + " FPS",
                   theme::kAccent2, true);
        } else {
            c.text(x + 2, y + h - 2, "A: gelişmiş ayarlar (demo, test)", theme::kDim);
        }
    }

void App::drawAdapters(Canvas& c, int x, int y, int w, int h) {
        if (h < 3) return;
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Ekran Kartları");
        int yy = y + 1;
        if (adapters_.empty()) {
            c.text(x + 2, yy, "DXGI adaptörü yok (CPU kullanılır)", theme::kDim);
            return;
        }
        for (const auto& a : adapters_) {
            if (yy + 1 >= y + h - 1) break;
            c.text(x + 2, yy, "#" + std::to_string(a.index) + " " + a.name, theme::kText, true, w - 4);
            const std::string info = "  " + a.vendorName + " · " + formatBytes(a.dedicatedVideoMemory) + " · FL " +
                                     (a.maxFeatureLevel.empty() ? "?" : a.maxFeatureLevel);
            const int n = c.text(x + 2, yy + 1, info, theme::kDim, false, w - 8);
            c.text(x + 3 + n, yy + 1, a.computeCapable ? "✓" : "✗", a.computeCapable ? theme::kGood : theme::kBad, true);
            yy += 2;
        }
    }

void App::drawPreview(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, demo_.running() ? theme::kBorderHi : theme::kBorder, theme::kPanel, "Önizleme");
        const int innerW = w - 4, innerRows = h - 3;
        const DemoConfig cfg = demo_.running() ? demo_.config() : currentConfig();
        // Fit the demo aspect ratio into the half-block pixel grid (1 cell = 1x2 px).
        int imgW = innerW;
        int imgH = imgW * cfg.height / std::max(1, cfg.width);
        if (imgH > innerRows * 2) {
            imgH = innerRows * 2;
            imgW = imgH * cfg.width / std::max(1, cfg.height);
        }
        imgH &= ~1;
        previewW_ = std::max(8, imgW);
        previewH_ = std::max(8, imgH);
        demo_.setPreviewSize(previewW_, previewH_);

        const int ix = x + 2 + (innerW - imgW) / 2;
        const int iy = y + 2;
        if (!demo_.running() || current_.image.empty()) {
#if defined(GARLYFG_HAS_LIVE)
            const char* msg = demo_.running() ? "Kareler hazırlanıyor..." : "D: sentetik demo (test sahnesi)";
#else
            const char* msg = demo_.running() ? "Kareler hazırlanıyor..." : "Enter: sentetik demo (test sahnesi)";
#endif
            c.text(x + (w - textWidth(msg)) / 2, y + h / 2, msg, theme::kDim);
#if defined(GARLYFG_HAS_LIVE)
            if (!demo_.running()) {
                const char* game = "Enter: OYUN MODU  ·  oyundayken Ctrl+Alt+G";
                c.text(x + (w - textWidth(game)) / 2, y + h / 2 - 2, game, theme::kAccent, true);
            }
#endif
            return;
        }
        if (current_.image.width == previewW_ && current_.image.height == previewH_) c.image(ix, iy, current_.image);
        else c.image(ix, iy, resizeBox(current_.image, previewW_, previewH_));

        std::string tag;
        Color tagBg;
        if (current_.generated) {
            tag = " ÜRETİLMİŞ KARE " + std::to_string(current_.subIndex) + "/" + std::to_string(current_.multiplier) + " ";
            tagBg = Color{200, 120, 0};
        } else {
            tag = " GERÇEK KARE #" + std::to_string(current_.realIndex) + " ";
            tagBg = Color{30, 140, 70};
        }
        c.textBg(x + 2, y + 1, tag, Color{255, 255, 255}, tagBg, true);
        const std::string q = "kuyruk " + std::to_string(demo_.queued()) + (slowmoFactor() > 1 ? "  ·  ağır çekim " + options_[kSlowmo].values[options_[kSlowmo].index] : "");
        c.text(x + w - textWidth(q) - 2, y + 1, q, theme::kDim);
    }

void App::drawStats(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Canlı Performans");
        const DemoStats st = demo_.stats();
        const int lx = x + 2, vx = x + 17;
        int yy = y + 1;
        auto row = [&](const char* label, const std::string& value, Color col = theme::kText) {
            if (yy >= y + h - 1) return;
            c.text(lx, yy, label, theme::kDim);
            c.text(vx, yy, value, col, false, w - 19);
            ++yy;
        };
        const DemoConfig cfg = demo_.running() ? demo_.config() : currentConfig();
        const double budget = 1000.0 / cfg.baseFps;
        row("Backend", st.backendName.empty() ? "-" : st.backendName, theme::kAccent);
        row("Cihaz", st.deviceName.empty() ? "-" : st.deviceName);
        row("Hedef", fmt("%.0f", cfg.baseFps) + " → " + fmt("%.0f", cfg.baseFps * cfg.settings.multiplier) + " FPS (" +
                         std::to_string(cfg.settings.multiplier) + "x)");
        const char* unit = st.gpuTimes ? " ms (GPU)" : " ms";
        row("Hareket", fmt("%.2f", st.motionMs) + unit);
        row("Ara kare", fmt("%.2f", st.genMsPerFrame) + unit + " / kare");
        row("İş yükü", fmt("%.2f", st.gpuWorkMs) + " ms / gerçek kare");
        row("Toplam", fmt("%.2f", st.submitMs) + " ms (okuma dahil " + fmt("%.2f", st.readbackMs) + ")");
        if (yy < y + h - 1) {
            c.text(lx, yy, "Bütçe", theme::kDim);
            const float frac = static_cast<float>(st.submitMs / budget);
            const int gw = std::max(8, w - 32);
            c.gauge(vx, yy, gw, frac, frac < 0.8f ? theme::kGood : (frac < 1.0f ? theme::kAccent2 : theme::kBad), theme::kBorder);
            c.text(vx + gw + 1, yy, fmt("%.0f%%", frac * 100.0) + " / " + fmt("%.1f", budget) + " ms",
                   frac < 1.0f ? theme::kGood : theme::kBad);
            ++yy;
        }
        row("Efektif FPS", demo_.running() ? fmt("%.1f", effectiveFps_) + "  (gösterilen " + std::to_string(shown_) + ")" : "-",
            theme::kAccent2);
        row("Sahne", "kesme " + std::to_string(st.sceneCuts) + " · tutarsız blok " + fmt("%.0f%%", st.inconsistent * 100.0) +
                         " · maliyet " + fmt("%.3f", st.meanCost));
        if (yy < y + h - 1) {
            c.text(lx, yy, "Süre geçmişi", theme::kDim);
            std::vector<float> hist(history_.begin(), history_.end());
            c.sparkline(vx, yy, w - 19, hist, static_cast<float>(budget), theme::kAccent);
        }
    }

void App::drawLog(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Günlük");
        std::lock_guard<std::mutex> lk(logMutex_);
        const int lines = h - 2;
        const int start = std::max(0, static_cast<int>(logs_.size()) - lines);
        for (int i = 0; i < lines && start + i < static_cast<int>(logs_.size()); ++i) {
            const std::string& s = logs_[start + i];
            const bool err = s.rfind("HATA", 0) == 0 || s.find("hatası") != std::string::npos;
            c.text(x + 2, y + 1 + i, s, err ? theme::kBad : theme::kText, false, w - 4);
        }
    }
#if defined(GARLYFG_HAS_LIVE)
void App::drawWizard(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Kurulum önerileri (herhangi bir tuş: kapat · Y: tekrar aç)");
        int yy = y + 1;
        auto line = [&](const std::string& t, Color col, bool bold = false) {
            if (yy < y + h - 1) c.text(x + 2, yy, t, col, bold, w - 4);
            ++yy;
        };
        line("Ekran kartı: " + (hints_.displayGpu.empty() ? std::string("?") : hints_.displayGpu) +
                 fmt(" · ekran %.0f Hz", hints_.refreshHz) + (hints_.hdr ? " · HDR açık" : ""),
             theme::kAccent, true);
        ++yy;
        if (hints_.nvidia) {
            line("1) NVIDIA Denetim Masası → 3B ayarlarını yönet → 'Arka Plan Uygulaması Maks. Kare Hızı' = Kapalı.", theme::kText);
            line("   Açıksa GarlyFG'nin overlay'i oyun öndeyken o değere kısılır.", theme::kDim);
        } else {
            line("1) Sürücünüzde arka plan uygulamalarına kare hızı sınırı varsa kapatın.", theme::kText);
        }
        line(std::string("2) Donanım hızlandırmalı GPU zamanlama (HAGS): ") +
                 (hints_.hags < 0 ? "bilinmiyor" : (hints_.hags ? "açık ✓" : "kapalı — Ayarlar → Ekran → Grafik'ten açın")),
             hints_.hags == 0 ? theme::kAccent2 : theme::kText);
        if (hints_.refreshHz > 1) {
            const double r = hints_.refreshHz;
            line("3) Oyunda kare hızı sınırı koyun ve V-Sync'i kapatın: 2x için " + fmt("%.0f", r / 2) + ", 3x için " +
                     fmt("%.0f", r / 3) + ", 4x için " + fmt("%.0f", r / 4) + " FPS;",
                 theme::kText);
            line("   'Ekrana uyarla' çarpanında sınır şart değil ama sabit bir FPS daha akıcıdır.", theme::kDim);
        }
        line("4) Oyunu pencereli veya kenarlıksız tam ekran çalıştırın (özel tam ekran yakalanamaz).", theme::kText);
        if (hints_.tearing)
            line(std::string("   VRR (G-SYNC / FreeSync) destekleniyor · Windows pencereli VRR ayarı: ") +
                     (hints_.windowedVrr < 0 ? "bilinmiyor" : (hints_.windowedVrr ? "açık" : "kapalı")) +
                     " · 'Ekrana uyarla' en yüksek tazelemeyi hedefler.",
                 theme::kDim);
        line("5) Oyun modunda T: bu oyun için otomatik başlatma (oyun öne gelince GarlyFG başlar).", theme::kText);
        line("   Her oyunun ayarları ayrı profil olarak saklanır (%APPDATA%\\GarlyFG\\profiller).", theme::kDim);
    }
#endif

void App::drawHelp(Canvas& c, int y, int W) {
        c.fill(0, y, W, 1, theme::kPanel);
        int x = 1;
        auto key = [&](const char* k, const char* d) {
            x += c.textBg(x, y, std::string(" ") + k + " ", Color{10, 10, 10}, theme::kAccent, true);
            x += c.text(x, y, std::string(" ") + d + "  ", theme::kDim);
        };
        key("↑↓", "seç");
        key("←→", "değiştir");
#if defined(GARLYFG_HAS_LIVE)
        if (liveRunning()) {
            key("O", "OYUN MODUNU DURDUR");
            key("T", autoStart_ ? "oto başlatma: açık" : "oto başlatma: kapalı");
        } else {
            key("Enter", "OYUN MODU");
        }
        key("Y", "öneriler");
        key("L", "profiller");
        key("Ctrl+Alt+G", "oyunda aç/kapat");
        key("A", advanced_ ? "basit" : "gelişmiş");
        if (advanced_) {
            key("D", "demo");
            key("F", "FPS sayacı");
        }
#else
        key("Enter", "demo");
#endif
        if (advanced_) {
            key("B", "benchmark");
            key("K", "kalite");
            key("S", "ağır çekim");
            key("P", "duraklat");
        }
        key("Q", "çıkış");
    }
#if defined(GARLYFG_HAS_LIVE)
void App::drawProfiles(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorderHi, theme::kPanel, "Oyun Profilleri");
        c.text(x + 2, y + 1, "Her oyunun ayarları ayrı saklanır (%APPDATA%\\GarlyFG\\profiller); oyun modu başlarken yüklenir.",
               theme::kDim, false, w - 4);
        const int listTop = y + 3, rows = h - 5;
        const int n = static_cast<int>(profileList_.size());
        if (n == 0)
            c.text(x + 2, listTop, "Henüz profil yok: bir oyunda oyun modunu başlatınca o oyunun profili oluşur.", theme::kDim,
                   false, w - 4);
        const int first = std::clamp(profSel_ - rows / 2, 0, std::max(0, n - rows));
        for (int i = 0; i < rows && first + i < n; ++i) {
            const ProfileEntry& p = profileList_[first + i];
            const int yy = listTop + i;
            const bool sel = first + i == profSel_;
            if (sel) c.fill(x + 1, yy, w - 2, 1, theme::kSelBg);
            c.text(x + 2, yy, sel ? "▸" : " ", theme::kAccent, true);
            const int nameW = std::max(12, w / 3);
            c.text(x + 4, yy, p.exe, sel ? theme::kAccent : theme::kText, sel, nameW);
            c.text(x + 5 + nameW, yy, p.summary, theme::kDim, false, std::max(8, w - nameW - 30));
            const std::string as = p.autoStart ? "oto başlatma: açık" : "oto başlatma: kapalı";
            c.text(x + w - 2 - textWidth(as), yy, as, p.autoStart ? theme::kAccent2 : theme::kDim);
        }
        c.text(x + 2, y + h - 2,
               profDeleteArmed_ ? "Silmek için X'e tekrar basın · başka tuş: vazgeç"
                                : "↑↓ seç · Enter ayarları yükle · W geçerli ayarları yaz · T oto başlatma · X sil · Esc kapat",
               profDeleteArmed_ ? theme::kBad : theme::kAccent2, false, w - 4);
    }

void App::drawPicker(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorderHi, theme::kPanel, "Oyun Modu · Pencere Seç");
        c.text(x + 2, y + 1, "Frame Gen uygulanacak oyun penceresini seçin (pencereli / kenarlıksız tam ekran).",
               theme::kDim, false, w - 4);
        const int listTop = y + 3, rows = h - 5;
        if (windows_.empty()) {
            c.text(x + 2, listTop, "Yakalanabilir pencere bulunamadı. R ile yenileyin.", theme::kBad);
            return;
        }
        const int first = std::clamp(pickSel_ - rows / 2, 0, std::max(0, static_cast<int>(windows_.size()) - rows));
        for (int i = 0; i < rows && first + i < static_cast<int>(windows_.size()); ++i) {
            const auto& win = windows_[first + i];
            const int yy = listTop + i;
            const bool sel = first + i == pickSel_;
            if (sel) c.fill(x + 1, yy, w - 2, 1, theme::kSelBg);
            c.text(x + 2, yy, sel ? "▸" : " ", theme::kAccent, true);
            const std::string size = std::to_string(win.width) + "x" + std::to_string(win.height);
            const int titleW = std::max(10, w - 40);
            c.text(x + 4, yy, win.title, sel ? theme::kAccent : theme::kText, sel, titleW);
            c.text(x + 5 + titleW, yy, win.process, theme::kDim, false, 22);
            c.text(x + w - 2 - textWidth(size), yy, size, theme::kDim);
        }
        c.text(x + 2, y + h - 2, "↑↓ seç · Enter başlat · R yenile · Esc kapat", theme::kAccent2);
    }

void App::drawLive(Canvas& c, int x, int y, int w, int h) {
        const LiveStats s = live_.stats();
        c.box(x, y, w, h, theme::kBorderHi, theme::kPanel, "Oyun Modu");
        int yy = y + 2;
        auto line = [&](const std::string& t, Color col, bool bold = false) {
            if (yy < y + h - 1) c.text(x + 3, yy, t, col, bold, w - 6);
            ++yy;
        };
        line("Hedef pencere : " + (s.target.empty() ? liveTitle_ : s.target), theme::kText, true);
        line("Durum         : " + s.status, s.overlayVisible ? theme::kGood : theme::kAccent2, true);
        line("Yakalama      : " + std::to_string(s.width) + "x" + std::to_string(s.height) + " · " + s.device, theme::kText);
        ++yy;
        const double target = s.targetFps > 0 ? std::min(s.targetFps, s.captureFps * 8.0) : s.captureFps * multiplier();
        line(fmt("Gerçek  %6.1f FPS", s.captureFps) + "   →   " + fmt("Çıkış  %6.1f FPS", s.outputFps) +
                 fmt("   (hedef %.0f", target) + fmt(", ekran %.0f Hz)", s.refreshHz),
             theme::kAccent, true);
        if (yy < y + h - 1 && target > 0) {
            const int gw = std::max(10, w - 26);
            const float frac = static_cast<float>(s.outputFps / target);
            c.text(x + 3, yy, "Hedefe ulaşma", theme::kDim);
            c.gauge(x + 18, yy, gw, frac, frac > 0.9f ? theme::kGood : theme::kBad, theme::kBorder);
            ++yy;
        }
        ++yy;
        if (!s.warning.empty()) line("⚠ " + s.warning, theme::kBad, true);
        line("Overlay yalnızca oyun penceresi öndeyken görünür ve tıklamaları oyuna geçirir.", theme::kDim);
        line("Oyun pencereli veya kenarlıksız tam ekran olmalı (özel tam ekran yakalanamaz).", theme::kDim);
        line("O: oyun modunu durdur · F: overlay FPS sayacı · ayar değişiklikleri anında uygulanır.", theme::kDim);
        line("Not: oyun içi sayaçlar (RTSS/Afterburner) sadece oyunun FPS'ini görür; GarlyFG çıkışını overlay'deki", theme::kDim);
        line("yeşil sayaç ve bu panel gösterir.", theme::kDim);
        if (s.captureApi == "DXGI")
            line("DXGI yakalama: overlay ekran yakalamadan hariç; OBS vb. üretilen kareleri kaydedemez (kayıt için WGC).",
                 theme::kAccent2);
    }

void App::drawLiveStats(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Canlı Performans · Oyun Modu");
        const LiveStats s = live_.stats();
        const int lx = x + 2, vx = x + 17;
        int yy = y + 1;
        auto row = [&](const char* label, const std::string& value, Color col = theme::kText) {
            if (yy >= y + h - 1) return;
            c.text(lx, yy, label, theme::kDim);
            c.text(vx, yy, value, col, false, w - 19);
            ++yy;
        };
        const double ratio = s.ratio > 0 ? s.ratio : multiplier();
        row("Cihaz", s.device.empty() ? "-" : s.device, theme::kAccent);
        if (s.recoveries > 0)
            row("Kurtarma", std::to_string(s.recoveries) + " kez yeniden kuruldu (son: " + s.lastRecovery + ")", theme::kAccent2);
        if (s.crossAdapter) row("Ekran GPU'su", s.displayGpu + " (çift GPU: kopya Windows'ta)", theme::kAccent2);
        row("Kare oranı", fmt("%.2fx", ratio) + (s.targetFps > 0 ? fmt(" (hedef %.0f FPS, kesirli)", s.targetFps) : " (sabit)"));
        row("Hareket", fmt("%.2f ms (GPU)", s.motionMs));
        row("Ara kare", fmt("%.2f ms (GPU) / kare", s.interpMs));
        row("İş yükü", fmt("%.2f ms / gerçek kare", s.motionMs + s.interpMs * std::max(0.0, ratio - 1.0)));
        row("Present", fmt("%.2f ms", s.presentMs), s.presentMs > 10 ? theme::kBad : theme::kText);
        row("Yakalama yolu", fmt("bekleme %.2f ms", s.acquireMs) + fmt(" · aktarım %.2f ms (CPU)", s.pushMs));
        row("Akış ölçeği", std::string(flowLevelName(s.flowLevel)) + (s.autoFlow ? " (otomatik)" : ""));
        if (s.vramMb > 0) row("VRAM", fmt("%.0f MB (GarlyFG süreci)", s.vramMb));
        if (s.powerSaver)
            row("Güç tasarrufu", s.integratedGpu ? std::string("açık · tümleşik GPU: Performans") : std::string("açık"));
        row("Yakalama", (s.captureApi.empty() ? std::string("-") : s.captureApi) + (s.hdr ? " · HDR (scRGB)" : "") +
                            (s.hags < 0 ? "" : (s.hags ? " · HAGS açık" : " · HAGS kapalı")));
        row("Vblank kilidi", s.vblankLocked ? "açık (" + std::to_string(s.displayDrops) + " çakışan kare atlandı)" : "kapalı");
        row("GPU önceliği", s.gpuPriority > 0 ? "+" + std::to_string(s.gpuPriority) + " (yükseltildi)" : "varsayılan",
            s.gpuPriority > 0 ? theme::kGood : theme::kDim);
        row("Gecikme", fmt("%.1f ms (gerçek kare → sunum)", s.latencyMs) +
                           (s.displayLatencyMs > 0 ? fmt(" · %.1f ms ekrana çıkış", s.displayLatencyMs) : std::string()));
        row("Kareler", std::to_string(s.realFrames) + " gerçek · " + std::to_string(s.generatedFrames) + " üretilmiş · " +
                           std::to_string(s.droppedCaptures) + " atlanan");
        row("Sahne", "kesme " + std::to_string(s.sceneCuts) + (s.sceneChange ? " · şu an kesme" : ""));
        if (yy < y + h - 1 && s.captureFps > 0) {
            const double budget = 1000.0 / s.captureFps;
            c.text(lx, yy, "Bütçe", theme::kDim);
            const float frac = static_cast<float>((s.motionMs + s.interpMs * std::max(0.0, ratio - 1.0)) / budget);
            const int gw = std::max(8, w - 32);
            c.gauge(vx, yy, gw, frac, frac < 0.8f ? theme::kGood : (frac < 1.0f ? theme::kAccent2 : theme::kBad), theme::kBorder);
            c.text(vx + gw + 1, yy, fmt("%.0f%%", frac * 100.0) + " / " + fmt("%.1f", budget) + " ms", theme::kDim);
            ++yy;
        }
        if (yy < y + h - 1) {
            c.text(lx, yy, "Süre geçmişi", theme::kDim);
            std::vector<float> hist(liveHistory_.begin(), liveHistory_.end());
            c.sparkline(vx, yy, w - 19, hist, s.captureFps > 0 ? static_cast<float>(1000.0 / s.captureFps) : 33.3f,
                        theme::kAccent);
        }
    }
#endif

}  // namespace gfg::app
