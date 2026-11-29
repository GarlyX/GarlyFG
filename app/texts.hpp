#pragma once
// User-facing texts of the TUI that are looked up by key (first step towards localisation; Turkish only).
// optionHelp texts are word-wrapped onto two lines of the settings panel, which is 32 characters wide in the
// narrowest layout: keep them to about 60 characters.

#include "app.hpp"

namespace gfg::app {

inline const char* optionHelp(int opt) {
    switch (opt) {
        case kMultiplier: return "Gerçek kare başına kare sayısı; 'Ekrana uyarla' kesirli.";
        case kQuality: return "Hareket tahmini: Performans ucuz, Kalite tam çözünürlük.";
        case kFlow: return "Akış çözünürlüğü; Otomatik GPU bütçesine göre seçer.";
        case kLatency: return "Düşük: hemen · Pürüzsüz: eşit aralık · Ultra: tahmin.";
        case kCounter: return "Overlay'deki FPS sayacı ve kare süresi grafiği.";
        case kSceneDetect: return "Kesmede iki sahne karışmaz; gerçek kare gösterilir.";
        case kAdapter: return "Frame Gen'in çalıştığı GPU; Otomatik en güçlü kart.";
        case kBackend: return "D3D11 (GPU) ya da CPU başvuru uygulaması (yavaş, test).";
        case kScene: return "Demo ve kalite testindeki sentetik sahne.";
        case kFps: return "Demo sahnesinin temel kare hızı (oyun FPS'i).";
        case kRes: return "Demo sahnesinin çözünürlüğü.";
        case kSlowmo: return "Demo önizlemesini yavaşlatır (ara kareleri incelemek).";
        case kHud: return "Sabit HUD ve altyazıları yerinde tutar (hayalet olmaz).";
        case kFallback: return "Hareket güvenilmezse en yakın gerçek kareye yaklaşır.";
        case kCaptureApi: return "WGC önerilir; DXGI'de overlay kayıtlarda görünmez.";
        case kNeural: return "Deneysel sinir ağı düzeltmesi; her sahnede kazandırmıyor.";
        case kCounterPos: return "Overlay sayacının köşesi; oyunda Ctrl+Alt+H gizler.";
        case kTarget: return "'Ekrana uyarla' çıkışı: ekran Hz ya da sabit bir FPS.";
        case kPower: return "Dizüstü / pil: tümleşik GPU'da Performans, en çok 120 FPS.";
        default: return "";
    }
}

}  // namespace gfg::app
