# GarlyFG

**Her ekran kartında çalışan Frame Generation — C++20, Direct2D arayüzlü.**

GarlyFG, iki gerçek kare arasındaki hareketi tahmin edip aralarına yapay kareler üretir
(**Frame Gen** 2x, **Multi Frame Gen** 3x / 4x). Üreticiye özel donanım (Tensor/Optical Flow
Accelerator vb.) gerektirmez: GPU yolu D3D11 compute shader (Feature Level 11_0) kullanır, yani
NVIDIA (Fermi+), AMD (HD 5000+) ve Intel (HD 4000+) dahil DX11 destekli her GPU'da çalışır.
GPU olmayan makinelerde aynı algoritmanın çok iş parçacıklı CPU sürümü devreye girer.

```
gerçek kare N ──┐                      ┌── üretilmiş N+¼ ── N+½ ── N+¾ ── gerçek kare N+1
                ├─ hareket tahmini ────┤
gerçek kare N+1 ┘  (ileri + geri)      └── (4x Multi Frame Gen)
```

## Özellikler

- **Frame Gen 2x** ve **Multi Frame Gen 3x / 4x** — hareket tahmini gerçek kare çifti başına bir kez yapılır,
  her ek kare sadece ucuz bir ara kare geçişidir.
- **Ekrana uyarla (kesirli çarpan)** — çıkış, oyunun FPS'inden bağımsız olarak ekran tazelemesine (veya seçilen
  hedefe) sabitlenir: 47 FPS → 200 Hz = 4.26x. Her çıkış karesi kendi içerik zamanını (t) alır.
- **Vendor bağımsız GPU backend** (D3D11 compute, çalışma anında derlenen HLSL) + **CPU referans backend**.
  İki backend aynı algoritmayı uygular; çıktıları birbirine ~60 dB PSNR ile eşittir.
- **Hiyerarşik blok eşleme**: luma piramidi, kaba seviyede tam arama, ince seviyelerde aday + yerel arama,
  komşu yayılımı (propagation) + **komşu medyanı düzgünlük cezası**, alt piksel parabolik iyileştirme, 3x3 medyan filtre.
- **Lanczos-3 renk örnekleme**: ince çizgiler ve doku yarım piksel kaymada bulanıklaşmaz (GPU'da orta iki dokunuş
  birleştirilerek 25 donanım bilinear okuması; Faz 4'teki Catmull-Rom'un yerine).
- **Çift yönlü akış + tutarlılık kontrolü**: örtüşme (occlusion) bölgelerinde doğru taraftan örnekleme.
- **Piksel başına aday seçimi** (13 aday): bilinear, sabit nokta yeniden örnekleme, sıfır ve köşe vektörleri;
  nesne kenarlarındaki hale (halo) etkisini azaltır.
- **Sahne kesmesi algılama**: ilgisiz iki kare asla harmanlanmaz, en yakın gerçek kare gösterilir.
- **Frame pacing**: EMA aralık tahmini + slot kuyruğu + gecikme sınırı.
- **Pencereli arayüz** (Direct2D / DirectWrite, ek kütüphane yok; OCCT tarzı koyu tema, kırmızı vurgu): oyun
  modu sayfasında pencere seçimi, canlı FPS / gecikme kutucukları ve grafikleri; açıklamalı ayarlar, oyun profilleri,
  telemetri (6 grafik, sensör tablosu, FPS dağılımı, CSV), bilgisayarın parçaları, kurulum önerileri, günlük.
- **Özelleştirilebilir FPS sayacı**: oyunun üstünde DirectWrite ile gerçek yazı tipi; konum, boyut, yazı tipi, renkler,
  arka plan, kontur, tek satır / liste düzeni ve gösterilen değerler ayarlardan, oyun sürerken anında değişir.

## Derleme

Gereksinimler: CMake 3.20+, C++20 derleyici (MSVC 2022 önerilir), Windows 10/11 SDK (D3D11 backend için).

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Visual Studio Developer PowerShell'de çalıştırın (veya `vcvars64.bat` sonrası).

| CMake seçeneği         | Varsayılan | Açıklama                         |
|------------------------|------------|----------------------------------|
| `GARLYFG_BUILD_APP`    | ON         | `garlyfg.exe` (arayüz) + `garlyfg-cli.exe` (konsol) |
| `GARLYFG_BUILD_TOOLS`  | ON         | `tools/` altındaki araçlar + testler |
| `GARLYFG_ENABLE_D3D11` | ON (Win)   | D3D11 compute backend            |

**Platform:** GarlyFG yalnızca **Windows 10/11** içindir (oyun modu Windows.Graphics.Capture, DXGI ve D3D11
kullanır; D3D11 her üreticinin ekran kartında çalışır). `-DGARLYFG_ENABLE_D3D11=OFF` yalnızca geliştirme / test
içindir (CPU backend + araçlar, oyun modu yok); MSVC ve clang ile uyarısız derlenip CPU testlerini geçiyor.

## Kullanım

```powershell
build\bin\garlyfg.exe                           # pencereli arayüz
build\bin\garlyfg-cli.exe --headless -m 4 --res 1920x1080 --frames 120
build\bin\garlyfg-cli.exe --help
```

**En kolay kullanım:** `garlyfg.exe`'yi açık bırakın, oyuna geçin ve **Ctrl+Alt+G**'ye basın → Frame Gen o anda
öndeki oyun penceresine uygulanır; tekrar basınca kapanır. **Ctrl+Alt+M** çarpanı (2x → 3x → 4x) değiştirir,
**Ctrl+Alt+H** overlay sayacını gizler. Ayrıntılı kullanım ve sorun giderme: **[docs/kilavuz.md](docs/kilavuz.md)**.

Arayüz sayfaları: **Oyun Modu** (pencere seç → OYUN MODUNU BAŞLAT; oyun otomatik önerilir; çalışırken canlı sayılar,
grafikler ve DURDUR) · **Ayarlar** (FPS sayacı tasarımı dahil) · **Profiller** · **Telemetri** · **Sistem** (işlemci,
ekran kartları, bellek, anakart, diskler, monitörler, Windows; kurulum önerileri, tanı raporu) · **Günlük**. `garlyfg-cli.exe` aynı programın konsol sürümüdür: komut satırı modları (`--capture`,
`--headless`, `--diag` …) için onu kullanın, kabuk çıktıyı bekler.

Temel ayarlar: **Çarpan** (2x/3x/4x), **Kalite** (Performans / Dengeli / Kalite), **Akış ölçeği** (Otomatik /
%100 / %50 / %25 / %12.5), **Gecikme** (Düşük / Dengeli / Pürüzsüz), **FPS sayacı**, **Kesme algılama**, **Ekran kartı**.
Akış ölçeği "Otomatik"te oyun modu GarlyFG'nin GPU süresini oyunun kare süresinin %80'i altında tutmak için
hareket çözünürlüğünü kendiliğinden düşürür / yükseltir. Ayarlar `%APPDATA%\GarlyFG\ayarlar.ini` dosyasına kaydedilir; günlük
`%LOCALAPPDATA%\GarlyFG\garlyfg.log` dosyasına yazılır (sorun bildirirken ekleyin). Yazılım rasterleştiriciler
(Microsoft Basic Render Driver / WARP) gerçek GPU olmadığı için listede gösterilmez.

## Oyun modu (gerçek oyunlarda Frame Gen)

`garlyfg.exe` açıkken oyuna geçip **Ctrl+Alt+G** (veya Oyun Modu sayfasında pencere seç → BAŞLAT): oyun penceresi yakalanır
(Windows.Graphics.Capture, isteğe bağlı DXGI), ara kareler GPU'da üretilir ve oyunun üstündeki tıklanmaz bir
overlay'de gösterilir. Oyuna kod enjekte edilmez. Pencereli veya kenarlıksız tam ekran gerekir.

Adım adım kullanım, ayarlar, kısayollar, profiller ve sorun giderme: **[docs/kilavuz.md](docs/kilavuz.md)**.
Teknik ayrıntılar (pacing, gecikme modları, HDR, çift GPU, kurtarma, DXGI): [docs/oyun_modu.md](docs/oyun_modu.md).

## Araçlar (`tools/`)

| Araç         | Ne yapar |
|--------------|----------|
| `fg_bench`   | Backend × çözünürlük × kalite × çarpan performans tablosu (yükleme / hareket / ara kare / maks FPS), CSV çıktısı, `--machine` (fg_ab için), `--scene` (ör. `scenecut` = hareket aramasının en kötü durumu) |
| `fg_quality` | Analitik sentetik sahnelerde (objects, pan, rotate, fast, scenecut) gerçeğe karşı PSNR/SSIM, **kenar PSNR** (gradyan ağırlıklı, hale ölçer) ve **titreme** (ardışık ara karelerde hata değişimi); naif karışım ve kopyalama ile karşılaştırma; `--ci` regresyon modu, `--compare` CPU↔GPU tutarlılığı, `--dump` görsel inceleme, `--corpus` / `--corpus-dir` kayıttan (toplu) değerlendirme, `--stride 2,3,4` çok adımlı |
| `fg_record`  | Bir pencereden ardışık kare kaydı (korpus). Oyunu 2x–4x FPS'te kaydedip `fg_quality --corpus KLASÖR --stride 2,3,4` ile aradaki gerçek karelere karşı ölçün; birden çok kayıt için `--corpus-dir ÜST_KLASÖR` |
| `fg_latency` | Uçtan uca gecikme: `fg_testwindow --flash N --flash-log F [--flash-patch]`'in beyaz karesinin ekranda (overlay dahil) görünme süresi; modları birbiriyle karşılaştırmak için (`--flash-patch` ile modlar ayrışır) |
| `fg_livecheck` | Canlı denetim: `fg_testwindow`'u kendisi açar, oyun modunu 9 senaryoda (WGC/DXGI, 2x/3x, ekrana uyarla, Ultra, HDR zorla, tazelemeye kilitli, güç tasarrufu, WARP çapraz GPU) çalıştırıp tek tablo verir; `--only`, `--seconds`, `--list` |
| `fg_soak`    | Dayanıklılık: rastgele sahne / çözünürlük / ön ayar / çarpan / ekstrapolasyon ile sürekli yeniden başlatma; hata ve bellek artışı denetimi |
| `fg_ab`      | İki komutu dönüşümlü çalıştırıp `result anahtar=değer` çıktılarının medyan/min/maks karşılaştırması (arka planda oyun açıkken bile adil A/B) |
| `fg_pacing`  | Titreşimli/takılmalı oyun kare akışı simülasyonu; anında / sabit adım / GarlyFG pacer karşılaştırması (ort. FPS, %1 düşük, std, p99, takılma, gecikme). `--refresh HZ` ekran modelini (kareler tazeleme anında görünür) ve vblank hizalamasını, `--present-jitter MS` Present zamanlama titreşimini ekler; `--target HZ` hedef FPS modunu en iyi sabit çarpanla içerik titremesi (tazeleme başına oyun zamanı ilerleyişinin std'si) ve tekrar eden tazeleme oranıyla karşılaştırır |
| `fg_gpuinfo` | DXGI adaptörlerini listeler; `--selftest` ile her GPU'da (ve WARP'ta) gerçek frame generation testi |
| `fg_imgtool` | İki BMP arasında ara kare üretimi, akış görselleştirme, sentetik test çifti üretimi, PSNR/SSIM farkı |
| `fg_testwindow` | Test oyunu: GPU'da çizilen 3B avlu (oyun HUD'u, altyazı, duman / patlama / yansıma, gece + fener, film greni, hareket bulanıklığı, takılma profilleri, bölümlü 62 sn rota, tam ekran); `--preset`, `--record` korpus, canlı tuşlar (F1) — kılavuz bölüm 10; `--flash N` gecikme ölçümü için |

## Ölçümler

Kalite, hız ve canlı oyun modu ölçümleri: [docs/olcumler.md](docs/olcumler.md). Kendi makinenizde:
`fg_quality` (kalite), `fg_bench --stages` (GPU aşama süreleri), `fg_livecheck` (canlı oyun modu senaryoları).

## Algoritma

1. **Luma piramidi** — Rec.709 luma, 2x2 kutu küçültme; en kaba seviye ~48x32 piksel.
2. **Hareket tahmini** (ileri A→B ve geri B→A), en kaba seviyeden `finestLevel`'a kadar, 8x8 blok:
   - kaba seviyede ±4 tam arama; ince seviyelerde ebeveyn vektörü ×2, iki ebeveyn komşusu ve sıfır aday,
     ardından ±r yerel arama. Maliyet = SAD + λ·|v − ebeveyn|.
   - **yayılım**: blok, 4 komşusunun vektörü veya 3x3 komşu medyanı daha iyi eşleşiyorsa onu alır. Maliyete
     `λn·|v − medyan|` (λn = 0.01) eklenir: periyodik doku / açıklık problemi yüzünden birden çok vektör eşit
     eşleştiğinde komşularla uyumlu olan kazanır (dönme +5 dB). Ebeveyne göre daha büyük λ denendi: dönmeyi
     iyileştiriyor ama ara seviyelerde tam sayı ebeveyn yüzünden kaydırmayı bozuyordu. Lucas–Kanade alt piksel
     iyileştirme de denendi ve hafifçe kötüleştirdiği için eklenmedi.
   - en ince seviyede **zamansal aday**: önceki kare çiftinin vektörü de denenir (daha kararlı, daha az titreme;
     sahne kesmesinden sonra atlanır).
   - **hızlı hareket kurtarma**: aday + yerel aramadan sonra hâlâ kötü eşleşen blok (ortalama luma farkı > 0.04)
     ±8 (Kalite: ±12; kaba seviyelerde tam çözünürlükte en az ±64 px kapsayacak kadar, en çok ±24) içinde tam aranır; küçük hızlı nesneler kaba seviyelerde kaybolduğu için hareketleri ince
     seviyede yeniden bulunur. En ince seviyede yapılmaz (blokların ~3/4'ü). GPU'da **işbirlikli**: grubun kötü
     blokları groupshared kuyruğa alınır, her birinin adayları 64 iş parçacığına bölünür (tek blok tüm dalgayı
     bekletmez): 1080p maliyeti +1.17 ms → +0.04..0.4 ms, sahne kesmesinde en fazla +0.9 ms. fast +1.5 dB.
   - en ince seviyede **alt piksel** parabol uydurma, sonra 3x3 **medyan**; medyan vektörü önceki çiftinkine
     1 px'ten yakınsa ona doğru çekilir (`0.8·(1 − d)`): çiftler arası alt piksel titremesi sönümlenir, gerçek
     hareket değişimleri (> 1 px) aynen geçer (**zamansal akış yumuşatma**, Faz 9).
3. **Tutarlılık**: ileri vektörün işaret ettiği bloktaki geri vektör ile karşılaştırılır; tutarsız blok oranı
   ve ortalama eşleşme maliyeti **sahne kesmesi** kararını verir.
4. **Ara kare** (t ∈ (0,1)), her piksel için 13 aday vektör içinden iki uç noktası (A'da p − t·v, B'de
   p + (1−t)·v) en iyi eşleşen seçilir; renkler örtüşme farkındalıklı ağırlıklarla karıştırılır:
   `wA = (1−t)/(1+(cA/τ)²)`, `wB = t/(1+(cB/τ)²)` (cA, cB: o taraftaki akışın v ile uyumsuzluğu).
   **Sabit katman maskesi** (her gerçek kare çifti için tam çözünürlükte bir geçiş): piksel iki karede değişmemiş
   (|ΔL| < 0.01, 3x3'te en az 6 piksel), yerel akış > 1 px ve sıfır vektörün 3x3 hatası akış vektörününkinin
   yarısından küçükse sabittir → v = 0; hareketli bir örnek sabit bir kaynak pikselden gelmez.
   Kaynak konumu karenin dışına düşen taraf (kaydırmada içeri giren / çıkan içerik) bilinmez sayılır ve ağırlığı
   sıfırlanır. Renkler Lanczos-3 ile örneklenir (Performans ön ayarında bilinear). **Aday budama:** çevredeki 4 grid vektörü 0.75 pikselden az ayrışıyorsa (düzgün hareket, karenin çoğu) köşe
   adayları atlanır ve 5 aday kullanılır; ara kare işi yaklaşık yarıya iner (WARP A/B: 370 → 194 ms), kalite aynı.

Kalite ön ayarları: **Performans** (hareket 1/4 çözünürlükte, kaba seviyelerde yayılım yok, ara karede 3 aday),
**Dengeli** (1/2), **Kalite** (tam çözünürlük, ±2 arama). Akış ölçeği ön ayardan bağımsız seçilebilir.
4x iş yükü (RTX 3080 Ti): 1080p Performans 1.83 / Dengeli 2.46 / Kalite 3.92 ms; 4K 4.63 / 7.35 / 12.94 ms.
Performans modu kaliteden 2–6 dB verir (yine de karışımın belirgin üstünde).

## Kütüphane API

```cpp
#include "garlyfg/garlyfg.hpp"

gfg::FGSettings s;
s.multiplier = 4;                          // 2x..4x
s.backend    = gfg::BackendType::Auto;     // D3D11 varsa GPU, yoksa CPU
gfg::FrameGenerator gen;
gen.initialize(1920, 1080, s, &err);

std::vector<gfg::OutputFrame> out;
gen.submit(frame, timestampSeconds, out);  // üretilmiş kareler + gerçek kare, sunum sırasıyla
```

Düşük seviye: `gfg::createAndInitialize()` → `IFrameInterpolator::pushFrame()` / `interpolate(t, &img)`.

## Yol haritası

Tamamlanan (ayrıntı: `CHANGELOG.md`):
- ✅ Oyun penceresi yakalama + overlay sunum + FramePacer (oyun modu)
- ✅ Shader önbelleği, HUD / altyazı koruması, hedef FPS, ekstrapolasyon, HDR, çift GPU
- ✅ 1.1: GatherRed ile hızlı hareket araması, seçim histerezisi, kenar arıtması, güç tasarrufu, overlay sayacı v2,
  VRR algılama, profil ekranı, kullanıcı kılavuzu, `fg_livecheck`, korpus araçları, gecikme ölçümü v2

Açık / araştırma:
- Titremeyi −%40 düşürmek (bugün −%23…−%35), çok hızlı hareket ve oklüzyon (katman ayrıştırma), yarı saydam HUD
- Nöral iyileştirmenin her sahnede kazandırması (şimdilik kapalı), ivmeli ekstrapolasyon
- Gerçek HDR / VRR monitör ve ikinci GPU ile canlı doğrulama (kullanıcı testi)

Planlanmıyor: Linux / Vulkan (yalnız Windows 10/11), sürücü profili yazma (NVAPI), özel tam ekran.

## Sürüm, CI ve paket

- Sürüm: **1.1.0-rc1** — değişiklikler `CHANGELOG.md`'de.
- GitHub Actions (`.github/workflows/ci.yml`): her push'ta Windows'ta (MSVC) derlenip ctest çalıştırılır; GPU'suz
  sunucuda D3D11 testleri WARP yazılım işleyicisinde koşar.
- Sürüm henüz yayınlanmadı (etiket / GitHub Release yok).
- Paket: `powershell -ExecutionPolicy Bypass -File scripts\package.ps1` → Release derleme + testler +
  `dist\GarlyFG-<sürüm>-win64.zip` (garlyfg.exe, tools\, README, CHANGELOG, docs\).
- Üçüncü taraf kod kullanılmadı (FSR3 / Lossless Scaling kodu alınmadı); nöral ağırlıklar bu projenin kendi
  eğitim betiğiyle sentetik sahnelerde üretildi. PyTorch yalnızca çevrimdışı eğitimde kullanılır.

## Lisans

Henüz bir lisans seçilmedi.
