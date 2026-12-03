#pragma once
// User-facing texts of the GUI that are looked up by key (first step towards localisation; Turkish only).
// optionHelp texts are word-wrapped onto two lines of the settings panel, which is 32 characters wide in the
// narrowest layout: keep them to about 60 characters.

#include "app.hpp"

namespace gfg::app {

// GUI texts (app.cpp, gui/). One place for wording changes and a later translation; the names follow
// the first words of each text.
namespace txt {
inline constexpr const char* k0fMbGarlyfgSureci = "%.0f MB (GarlyFG süreci)";
inline constexpr const char* k1NvidiaDenetimMasasi = "1) NVIDIA Denetim Masası → 3B ayarlarını yönet → 'Arka Plan Uygulaması Maks. Kare Hızı' = Kapalı.";
inline constexpr const char* k1SurucunuzdeArkaPlan = "1) Sürücünüzde arka plan uygulamalarına kare hızı sınırı varsa kapatın.";
inline constexpr const char* k1fMsEkranaCikis = " · %.1f ms ekrana çıkış";
inline constexpr const char* k1fMsGercekKare = "%.1f ms (gerçek kare → sunum)";
inline constexpr const char* k2DonanimHizlandirmaliGpu = "2) Donanım hızlandırmalı GPU zamanlama (HAGS): ";
inline constexpr const char* k2xYavas = "2x yavaş";
inline constexpr const char* k3OyundaKareHizi = "3) Oyunda kare hızı sınırı koyun ve V-Sync'i kapatın: 2x için ";
inline constexpr const char* k3xIcin = ", 3x için ";
inline constexpr const char* k4OyunuPencereliVeya = "4) Oyunu pencereli veya kenarlıksız tam ekran çalıştırın (özel tam ekran yakalanamaz).";
inline constexpr const char* k4xIcin = ", 4x için ";
inline constexpr const char* k4xYavas = "4x yavaş";
inline constexpr const char* k5OyunModundaT = "5) Oyun modunda T: bu oyun için otomatik başlatma (oyun öne gelince GarlyFG başlar).";
inline constexpr const char* k8xYavas = "8x yavaş";
inline constexpr const char* kAGelismisAyarlarDemo = "A: gelişmiş ayarlar (demo, test)";
inline constexpr const char* kAcik = "açık.";
inline constexpr const char* kAcik2 = "açık";
inline constexpr const char* kAcik3 = "Açık";
inline constexpr const char* kAcik4 = "açık ✓";
inline constexpr const char* kAcik5 = "açık (";
inline constexpr const char* kAcikDeneysel = "Açık (deneysel)";
inline constexpr const char* kAcikOyunOneGelince = "açık (oyun öne gelince oyun modu başlar)";
inline constexpr const char* kAcikTumlesikGpuPerformans = "açık · tümleşik GPU: Performans";
inline constexpr const char* kAciksaGarlyfgNinOverlay = "   Açıksa GarlyFG'nin overlay'i oyun öndeyken o değere kısılır.";
inline constexpr const char* kAdiminda = "\" adımında, ";
inline constexpr const char* kAdiminda2 = "\" adımında. ";
inline constexpr const char* kAgirCekim = "Ağır çekim";
inline constexpr const char* kAgirCekim2 = "  ·  ağır çekim ";
inline constexpr const char* kAgirCekim3 = "ağır çekim";
inline constexpr const char* kAkisOlcegi = "Akış ölçeği";
inline constexpr const char* kAktarim2fMsCpu = " · aktarım %.2f ms (CPU)";
inline constexpr const char* kAyarlarGelismis = "Ayarlar · gelişmiş";
inline constexpr const char* kAyarlarSurum2Bicimine = "Ayarlar sürüm 2 biçimine taşındı: ";
inline constexpr const char* kBenchmarkHatasi = "Benchmark hatası: ";
inline constexpr const char* kBenchmarkTamamlandi = "Benchmark tamamlandı.";
inline constexpr const char* kBirTestZatenCalisiyor = "Bir test zaten çalışıyor, lütfen bekleyin.";
inline constexpr const char* kButce = "Bütçe";
inline constexpr const char* kCakisanKareAtlandi = " çakışan kare atlandı)";
inline constexpr const char* kCalisiyor = "çalışıyor";
inline constexpr const char* kCalisiyor2 = "● ÇALIŞIYOR ";
inline constexpr const char* kCanliPerformans = "Canlı Performans";
inline constexpr const char* kCanliPerformansOyunModu = "Canlı Performans · Oyun Modu";
inline constexpr const char* kCarpan = "Çarpan";
inline constexpr const char* kCiftGpuKopyaWindows = " (çift GPU: kopya Windows'ta)";
inline constexpr const char* kCikis = "çıkış";
inline constexpr const char* kCikis61fFps = "Çıkış  %6.1f FPS";
inline constexpr const char* kCokHizliHareket = "Çok hızlı hareket";
inline constexpr const char* kCozunurluk = "Çözünürlük";
inline constexpr const char* kCtrlAltGOnde = "Ctrl+Alt+G: önde bir oyun penceresi yok. Önce oyuna geçin, sonra Ctrl+Alt+G'ye basın.";
inline constexpr const char* kCtrlAltGOyun = "Ctrl+Alt+G: oyun modu kapatılıyor.";
inline constexpr const char* kCtrlAltHOverlay = "Ctrl+Alt+H: overlay sayacı ";
inline constexpr const char* kCtrlAltMCarpan = "Ctrl+Alt+M: çarpan ";
inline constexpr const char* kDegistir = "değiştir";
inline constexpr const char* kDemoBasladi = "Demo başladı: ";
inline constexpr const char* kDonme = "Dönme";
inline constexpr const char* kDusuk = "Düşük";
inline constexpr const char* kDxgiAdaptoruYokCpu = "DXGI adaptörü yok (CPU kullanılır)";
inline constexpr const char* kDxgiYakalamaOverlayEkran = "DXGI yakalama: overlay ekran yakalamadan hariç; OBS vb. üretilen kareleri kaydedemez (kayıt için WGC).";
inline constexpr const char* kEkranKarti = " ekran kartı.";
inline constexpr const char* kEkranKarti2 = "Ekran kartı: ";
inline constexpr const char* kEkranKartlari = "Ekran Kartları";
inline constexpr const char* kEkranaUyarlaCarpanindaSinir = "   'Ekrana uyarla' çarpanında sınır şart değil ama sabit bir FPS daha akıcıdır.";
inline constexpr const char* kEkranaUyarlaEnYuksek = " · 'Ekrana uyarla' en yüksek tazelemeyi hedefler.";
inline constexpr const char* kEnterIleSentetikDemoyu = "Oyun modu bu derlemede yok (D3D11 kapalı).";
inline constexpr const char* kFpsSayaci = "FPS sayacı";
inline constexpr const char* kGecerliAyarlarProfileYazildi = "Geçerli ayarlar profile yazıldı: ";
inline constexpr const char* kGelismis = "gelişmiş";
inline constexpr const char* kGercek = " gerçek · ";
inline constexpr const char* kGercek61fFps = "Gerçek  %6.1f FPS";
inline constexpr const char* kGercekKare = " GERÇEK KARE #";
inline constexpr const char* kGercekKareIslendiBackend = " gerçek kare işlendi, backend ";
inline constexpr const char* kGosterilen = "  (gösterilen ";
inline constexpr const char* kGpuOnceligi = "GPU önceliği";
inline constexpr const char* kGucTasarrufu = " · güç tasarrufu";
inline constexpr const char* kGucTasarrufu2 = "Güç tasarrufu";
inline constexpr const char* kGunluk = "Günlük";
inline constexpr const char* kHagsAcik = " · HAGS açık";
inline constexpr const char* kHagsKapali = " · HAGS kapalı";
inline constexpr const char* kHataOyunModu3 = "HATA: oyun modu 3 saniyede durmadı (\"";
inline constexpr const char* kHataOyunModuBaslatilamadi = "HATA: oyun modu başlatılamadı: ";
inline constexpr const char* kHatasi = "hatası";
inline constexpr const char* kHdrAcik = " · HDR açık";
inline constexpr const char* kHedefeUlasma = "Hedefe ulaşma";
inline constexpr const char* kHenuzProfilYokBir = "Henüz profil yok: bir oyunda oyun modunu başlatınca o oyunun profili oluşur.";
inline constexpr const char* kHerOyununAyarlariAyri = "   Her oyunun ayarları ayrı profil olarak saklanır (%APPDATA%\\GarlyFG\\profiller).";
inline constexpr const char* kHerOyununAyarlariAyri2 = "Her oyunun ayarları ayrı saklanır (%APPDATA%\\GarlyFG\\profiller); oyun modu başlarken yüklenir.";
inline constexpr const char* kHizliHareket = "Hızlı hareket";
inline constexpr const char* kHizliHareketFallback = "Hızlı hareket fallback";
inline constexpr const char* kIsYuku = "İş yükü";
inline constexpr const char* kKaliteTestiBasliyorSahne = "Kalite testi başlıyor (sahne: ";
inline constexpr const char* kKaliteTestiHatasi = "Kalite testi hatası: ";
inline constexpr const char* kKapali = "kapalı.";
inline constexpr const char* kKapali2 = "kapalı";
inline constexpr const char* kKapali3 = "Kapalı";
inline constexpr const char* kKapaliAyarlarEkranGrafik = "kapalı — Ayarlar → Ekran → Grafik'ten açın";
inline constexpr const char* kKareOrani = "Kare oranı";
inline constexpr const char* kKarelerHazirlaniyor = "Kareler hazırlanıyor...";
inline constexpr const char* kKaydirma = "Kaydırma";
inline constexpr const char* kKesmeAlgila = "Kesme algıla";
inline constexpr const char* kKurulumOnerileriHerhangiBir = "Kurulum önerileri (herhangi bir tuş: kapat · Y: tekrar aç)";
inline constexpr const char* kMsGercekKare = " ms / gerçek kare";
inline constexpr const char* kNKurulumOnerileriN = "\n--- kurulum önerileri ---\n";
inline constexpr const char* kNOyunModuPencere = "\n--- oyun modu pencere seçici ---\n";
inline constexpr const char* kNoralIyilestirme = "Nöral iyileştirme";
inline constexpr const char* kNotOyunIciSayaclar = "Not: oyun içi sayaçlar (RTSS/Afterburner) sadece oyunun FPS'ini görür; GarlyFG çıkışını overlay'deki";
inline constexpr const char* kOOyunModunuDurdur = "O: oyun modunu durdur · F: overlay FPS sayacı · ayar değişiklikleri anında uygulanır.";
inline constexpr const char* kOnerilen = " Önerilen: ";
inline constexpr const char* kOneriler = "öneriler";
inline constexpr const char* kOnizleme = "Önizleme";
inline constexpr const char* kOnizlemeDevamEdiyor = "Önizleme devam ediyor.";
inline constexpr const char* kOnizlemeDuraklatildi = "Önizleme duraklatıldı.";
inline constexpr const char* kOtoBaslatmaAcik = "oto başlatma: açık";
inline constexpr const char* kOtoBaslatmaKapali = "oto başlatma: kapalı";
inline constexpr const char* kOtomatikBaslatma = ": otomatik başlatma ";
inline constexpr const char* kOtomatikBaslatma2 = "Otomatik başlatma: ";
inline constexpr const char* kOtomatikBaslatmaAcik = " (otomatik başlatma açık)";
inline constexpr const char* kOverlayFpsSayaciAcik = "Overlay FPS sayacı açık.";
inline constexpr const char* kOverlayFpsSayaciKapali = "Overlay FPS sayacı kapalı.";
inline constexpr const char* kOverlayYalnizcaOyunPenceresi = "Overlay yalnızca oyun penceresi öndeyken görünür ve tıklamaları oyuna geçirir.";
inline constexpr const char* kOyunModuPencereSec = "Oyun Modu · Pencere Seç";
inline constexpr const char* kOyunModuZatenCalisiyor = "Oyun modu zaten çalışıyor. Durdurmak için Oyun Modu sayfasında DURDUR'a basın.";
inline constexpr const char* kOyunPencereliVeyaKenarliksiz = "Oyun pencereli veya kenarlıksız tam ekran olmalı (özel tam ekran yakalanamaz).";
inline constexpr const char* kOyunPenceresineGecinOverlay = ". Oyun penceresine geçin; overlay oyun öndeyken görünür.";
inline constexpr const char* kOyundaAcKapat = "oyunda aç/kapat";
inline constexpr const char* kParcaciklar = "Parçacıklar";
inline constexpr const char* kIvmeliHareket = "İvmeli hareket";
inline constexpr const char* kTahminModu = " · tahmin (ileriye)";
inline constexpr const char* kYarimHiz = " · yarım hız (GPU dolu)";
inline constexpr const char* kPencereBulunduSecEnter = " pencere bulundu. ↑↓ seç, Enter başlat, T test oyunu, R yenile, Esc kapat.";
inline constexpr const char* kTestOyunuBaslatildi = "Test oyunu başlatıldı (fg_testwindow, 40 FPS); penceresi açılınca oyun modu başlar. Pencerede F1 tuşları gösterir.";
inline constexpr const char* kTestOyunuYok = "fg_testwindow.exe bulunamadı (garlyfg.exe'nin yanında ya da tools klasöründe olmalı).";
inline constexpr const char* kTestOyunuAcilmadi = "Test oyununun penceresi 10 sn içinde açılmadı.";
inline constexpr const char* kPencereCokKucukEn = "Pencere çok küçük: en az 90x28 gerekli (";
inline constexpr const char* kProfilAyarlariYuklendi = "Profil ayarları yüklendi: ";
inline constexpr const char* kProfilYuklendi = "Profil yüklendi: ";
inline constexpr const char* kProfiliniSilmekIcinX = " profilini silmek için X'e tekrar basın.";
inline constexpr const char* kPuruzsuz = "Pürüzsüz";
inline constexpr const char* kQCikis = "Q: çıkış";
inline constexpr const char* kSagAlt = "Sağ alt";
inline constexpr const char* kSagUst = "Sağ üst";
inline constexpr const char* kSayacKonumu = "Sayaç konumu";
inline constexpr const char* kSec = "seç";
inline constexpr const char* kSecEnterAyarlariYukle = "↑↓ seç · Enter ayarları yükle · W geçerli ayarları yaz · T oto başlatma · X sil · Esc kapat";
inline constexpr const char* kSecEnterBaslatR = "↑↓ seç · Enter başlat · T test oyunu · R yenile · Esc kapat";
inline constexpr const char* kSilmekIcinXE = "Silmek için X'e tekrar basın · başka tuş: vazgeç";
inline constexpr const char* kSolUst = "Sol üst";
inline constexpr const char* kSonucDikkatKarisimdanIyi = "  Sonuç: DİKKAT - karışımdan iyi değil.";
inline constexpr const char* kSonucGarlyfgNaifKarisimdan = "  Sonuç: GarlyFG naif karışımdan daha iyi.";
inline constexpr const char* kSuAnKesme = " · şu an kesme";
inline constexpr const char* kSureGecmisi = "Süre geçmişi";
inline constexpr const char* kTakilanCagriYigini = "Takılan çağrı yığını: ";
inline constexpr const char* kTerminalAcilamadiKonsolDegil = "Terminal açılamadı (konsol değil?). --headless veya --help kullanın.\n";
inline constexpr const char* kTestCalisiyor = "◌ TEST ÇALIŞIYOR ";
inline constexpr const char* kTutarsizBlok = " · tutarsız blok ";
inline constexpr const char* kUretilmis = " üretilmiş · ";
inline constexpr const char* kUretilmisKare = " ÜRETİLMİŞ KARE ";
inline constexpr const char* kUyariCtrlAltM = "UYARI: Ctrl+Alt+M başka bir program tarafından kullanılıyor; çarpanı burada Ayarlar'dan değiştirin.";
inline constexpr const char* kUyariCtrlAltH = "UYARI: Ctrl+Alt+H başka bir program tarafından kullanılıyor; sayacı burada Ayarlar'dan açıp kapatın.";
inline constexpr const char* kUyariCtrlAltG = "UYARI: Ctrl+Alt+G kısayolu başka bir program tarafından kullanılıyor; oyunu Oyun Modu sayfasından seçin.";
inline constexpr const char* kVarsayilan = "varsayılan";
inline constexpr const char* kVrrGSyncFreesync = "   VRR (G-SYNC / FreeSync) destekleniyor · Windows pencereli VRR ayarı: ";
inline constexpr const char* kYaDaBuradaEnter = "Ya da Oyun Modu sayfasında oyun penceresini seçip OYUN MODUNU BAŞLAT'a basın.";
inline constexpr const char* kYakalanabilirPencereBulunamadiR = "Yakalanabilir pencere bulunamadı. Oyunu açıp Yenile'ye basın.";
inline constexpr const char* kYariSaydamHud = "Yarı saydam HUD";
inline constexpr const char* kYesilSayacVeBu = "yeşil sayaç ve bu panel gösterir.";
inline constexpr const char* kYuksek = "Yüksek";
inline constexpr const char* kYukseltildi = " (yükseltildi)";
}  // namespace txt

inline const char* optionHelp(int opt) {
    switch (opt) {
        case kMultiplier: return "Gerçek kare başına kare sayısı; 'Ekrana uyarla' kesirli.";
        case kQuality: return "Hareket tahmini: Performans ucuz, Kalite tam çözünürlük.";
        case kFlow: return "Akış çözünürlüğü; Otomatik GPU bütçesine göre seçer.";
        case kLatency: return "Otomatik / Düşük: ara kare, temiz görüntü · Ultra: tahmin, en düşük gecikme; hızlı harekette ara kareye geçer.";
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
        case kNeural: return "Deneysel; oyunda pahalı: ara kare 3-8 ms (normal ~1), +140 MB VRAM, gecikme artar. Önerilmez.";
        case kCounterPos: return "Overlay sayacının köşesi; oyunda sayaç kısayoluyla (varsayılan Ctrl+Alt+H) gizlenir.";
        case kTarget: return "'Ekrana uyarla' çıkışı: ekran Hz ya da sabit bir FPS.";
        case kPower: return "Dizüstü / pil: tümleşik GPU'da Performans, en çok 120 FPS.";
        default: return "";
    }
}

}  // namespace gfg::app
