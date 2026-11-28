# GarlyFG

**Her ekran kartında çalışan Frame Generation — C++20, terminal arayüzlü.**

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
- **Terminal UI**: canlı truecolor önizleme (yarım blok karakterler), ayarlar, GPU listesi, canlı performans,
  bütçe göstergesi, süre grafiği, tek tuşla benchmark ve kalite testi.

## Derleme

Gereksinimler: CMake 3.20+, C++20 derleyici (MSVC 2022 önerilir), Windows 10/11 SDK (D3D11 backend için).

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Visual Studio Developer PowerShell'de çalıştırın (veya `vcvars64.bat` sonrası). Windows dışı platformlarda
D3D11 backend otomatik kapanır; CPU backend, araçlar ve terminal arayüzü taşınabilir C++'tır.

| CMake seçeneği         | Varsayılan | Açıklama                         |
|------------------------|------------|----------------------------------|
| `GARLYFG_BUILD_APP`    | ON         | `garlyfg` terminal uygulaması    |
| `GARLYFG_BUILD_TOOLS`  | ON         | `tools/` altındaki araçlar + testler |
| `GARLYFG_ENABLE_D3D11` | ON (Win)   | D3D11 compute backend            |

**Platform:** GarlyFG yalnızca **Windows 10/11** içindir (oyun modu Windows.Graphics.Capture, DXGI ve D3D11
kullanır; D3D11 her üreticinin ekran kartında çalışır). `-DGARLYFG_ENABLE_D3D11=OFF` yalnızca geliştirme / test
içindir (CPU backend + araçlar, oyun modu yok); MSVC ve clang ile uyarısız derlenip CPU testlerini geçiyor.

## Kullanım

```powershell
build\bin\garlyfg.exe                       # interaktif terminal arayüzü
build\bin\garlyfg.exe --headless -m 4 --res 1920x1080 --frames 120
build\bin\garlyfg.exe --help
```

**En kolay kullanım:** `garlyfg.exe`'yi açık bırakın, oyuna geçin ve **Ctrl+Alt+G**'ye basın → Frame Gen o anda
öndeki oyun penceresine uygulanır; tekrar basınca kapanır. **Ctrl+Alt+M** çarpanı (2x → 3x → 4x) değiştirir.

Arayüz tuşları: **`Enter` oyun modu** (pencere seç → Enter; oyun otomatik önerilir) · `O` oyun modunu durdur ·
`↑↓` seç · `←→` değiştir · `A` gelişmiş ayarlar · `Q` çıkış. Gelişmiş modda ayrıca `D` demo, `F` FPS sayacı,
`B` benchmark, `K` kalite testi, `S` ağır çekim, `P` duraklat. Pencere en az 90x28 karakter olmalı.

Temel ayarlar: **Çarpan** (2x/3x/4x), **Kalite** (Performans / Dengeli / Kalite), **Akış ölçeği** (Otomatik /
%100 / %50 / %25 / %12.5), **Gecikme** (Düşük / Dengeli / Pürüzsüz), **FPS sayacı**, **Kesme algılama**, **Ekran kartı**.
Akış ölçeği "Otomatik"te oyun modu GarlyFG'nin GPU süresini oyunun kare süresinin %80'i altında tutmak için
hareket çözünürlüğünü kendiliğinden düşürür / yükseltir. Ayarlar `%APPDATA%\GarlyFG\ayarlar.ini` dosyasına kaydedilir; günlük
`%LOCALAPPDATA%\GarlyFG\garlyfg.log` dosyasına yazılır (sorun bildirirken ekleyin). Yazılım rasterleştiriciler
(Microsoft Basic Render Driver / WARP) gerçek GPU olmadığı için listede gösterilmez.

## Oyun modu (gerçek oyunlarda Frame Gen)

GarlyFG, seçilen oyun penceresini **Windows.Graphics.Capture** ile yakalar, ara kareleri GPU'da üretir ve
oyunun tam üstündeki **tıklama geçirgen** bir overlay penceresinde (DirectComposition) FramePacer
zamanlamasıyla sunar. Yakalama, üretim ve sunum aynı D3D11 cihazında çalışır; CPU'ya kopya yoktur.

```powershell
build\bin\garlyfg.exe                                   # arayüzde Enter → pencere seç → Enter
build\bin\garlyfg.exe --list-windows                    # yakalanabilir pencereler
build\bin\garlyfg.exe --capture "oyun adı" -m 2         # arayüzsüz oyun modu (Ctrl+C ile dur)
build\bin\garlyfg.exe --capture "oyun adı" -m auto      # ekrana uyarla: çıkış = ekran tazelemesi
build\bin\garlyfg.exe --capture "oyun adı" --target 120 # sabit 120 FPS çıkış (kesirli çarpan)
```

- **Ekrana uyarla** (arayüzde Çarpan = "Ekrana uyarla", `-m auto`): oyun FPS'i dalgalansa da çıkış ekran
  tazelemesinde kalır; çarpan kesirlidir (en fazla 8x). Ölçüm (`fg_testwindow`, 200 Hz ekran, RTX 3080 Ti):

  | Oyun FPS | Mod | Çıkış | Oran | Gecikme |
  |---|---|---|---|---|
  | 30 | ekrana uyarla | 198.5 FPS | 6.93x | 27 ms |
  | 47 | ekrana uyarla | 200–201 FPS | 4.20x | 18 ms |
  | 60 | ekrana uyarla | 199.7 FPS | 3.30x | 13 ms |
  | 60 | sabit 3x | 163–172 FPS | 3x | 13–15 ms |
  | 40 | `--target 120` | 119.9 FPS | 3.02x | 17.5 ms |

  Simülasyonda (`fg_pacing --refresh 200 --target 200`) içerik titremesi sabit çarpana göre 1.5–3.2 ms'den
  ~1.2 ms'ye, tekrar eden tazeleme oranı %7–29'dan ~%3'e iner.

- Oyun **pencereli** veya **kenarlıksız tam ekran** çalışmalı (özel/exclusive tam ekran yakalanamaz).
- **Güvenilirlik:** GPU sıfırlanırsa (TDR / sürücü güncellemesi) ya da oyun penceresi başka bir monitöre
  taşınırsa oyun modu yakalamayı, ara kare üretimini ve overlay'i kendiliğinden yeniden kurar (panelde "Kurtarma",
  özette "yeniden kurulum N"); 5 başarısız deneme üst üste gelirse durur. Denendi: benzetimli cihaz kaybı
  (`GARLYFG_TEST_DEVICE_LOSS=3`) ve 200 Hz → 75 Hz monitöre taşıma, ikisinde de 30 → 60 FPS ~1 sn içinde sürdü.
  Çökme olursa `%LOCALAPPDATA%\GarlyFG\crash\` altına minidump yazılır; `garlyfg --diag` sürüm, Windows, GPU'lar,
  HAGS/HDR/Hz, ayarlar, profiller, son log satırları ve döküm listesiyle bir tanı raporu üretir. `fg_soak` uzun
  süre rastgele ayarlarla yeniden başlatarak hata ve bellek sızıntısı arar (RTX 3080 Ti, 2 dk: 210 oturum,
  0 hata, bellek artışı yok).
- **Oyun profilleri:** her oyunun (exe adına göre) ayarları `%APPDATA%\GarlyFG\profiller\<exe>.ini` dosyasında ayrı
  saklanır ve oyun modu o oyunla başlarken yüklenir. Oyun modunda **T** o oyun için **otomatik başlatmayı** açar:
  oyun öne geldiğinde GarlyFG kendiliğinden başlar (O ile durdurulursa oyun önde kaldığı sürece yeniden başlamaz).
- **Kurulum önerileri:** ilk açılışta (ve **Y** ile) sisteme göre öneriler gösterilir: NVIDIA arka plan kare hızı
  sınırı, HAGS durumu, ekran tazelemesine göre çarpan başına önerilen oyun FPS sınırı.
- **Overlay grafiği:** FPS sayacının altında son 32 çıkış karesinin süresi çubuk grafik olarak görünür (yarım
  yükseklik = hedef; yeşil ≤ 1.2x, sarı ≤ 1.5x, kırmızı = takılma).
- Overlay yalnızca oyun penceresi ön plandayken görünür; Alt+Tab ile çıkınca gizlenir.
- Windows 10 1903+ gerekir (Windows 11'de sarı yakalama çerçevesi kapatılır).
- **NVIDIA kullanıcıları:** Denetim Masası → *3B ayarlarını yönet* → **Arka Plan Uygulaması Maks. Kare Hızı**
  açıksa, oyun ön plandayken overlay o değere (ör. 30 FPS) kısılır. Kapatın (genel veya `garlyfg.exe` için).
  GarlyFG bu durumu algılayıp arayüzde uyarı gösterir. Etkisi aşağıdaki ölçümlerde.
- **FPS'i nereden okumalı?** MSI Afterburner/RTSS gibi oyun içi sayaçlar sadece **oyunun** kare hızını görür;
  GarlyFG'nin ürettiği kareler ayrı overlay penceresinde olduğu için onlara görünmez. Gerçek çıkışı overlay'in sol
  üstündeki yeşil sayaç (`2x 68>117 FPS` = oyun 68 → ekrana 117) ve arayüzdeki "Oyun Modu" paneli gösterir.
  Sayaç arayüzde `F` ile, komut satırında `--no-counter` ile kapatılır.
- **GPU payı:** Oyun ekran kartını %99 kullanıyorsa GarlyFG'nin işleri sıra bekler (paneldeki "Hareket" süresi
  uzar, "Bütçe" %100'ü geçer, çıkış hedefin altında kalır). Oyunda bir **kare hızı sınırı** koyun (ör. 200 Hz ekranda
  60 FPS + 3x veya 50 FPS + 4x) ve oyunun V-Sync'ini kapatın. GarlyFG ayrıca kendi GPU önceliğini yükseltir.
- **Gecikme:** Oyun modu varsayılan olarak asenkron çalışır (GPU'yu beklemeden işleri kuyruğa verir, CPU en fazla
  1 kare önde) ve "Düşük" gecikme modundadır. Ölçüm (2x, 60 FPS kaynak, oyun GPU'yu kullanırken):

  | Boru hattı | Gecikme | Çıkış (hedef 120) | Atlanan kare |
  |---|---|---|---|
  | Eski: senkron + pürüzsüz | 21–22 ms | 108–111 FPS | 36–47 |
  | **Yeni: asenkron + düşük** | **10–16 ms** | **119.4 FPS** | **3–6** |

  Daha düzgün kare aralığı isterseniz Gecikme = Pürüzsüz seçin (`--latency smooth`).
- **Ekran tazelemesi:** Overlay, DWM yeni kare alabilene kadar bekleyen *waitable* swap chain kullanır
  (Present içinde bloklanmaz). `--vblank on` (deneysel) kareleri monitörün tazeleme anlarına hizalar ve aynı
  tazelemeye düşecek ara kareleri atlar. Ölçüm (3x / 60 FPS, 200 Hz): kilit açık 145.6 FPS, kapalı 162–172 FPS —
  bekleme döngüyü geciktirip yakalama karesi kaybettirdiği için varsayılan kapalıdır.
- **Yakalama arka ucu** (`--capture-api auto|wgc|dxgi`): varsayılan Windows.Graphics.Capture. `dxgi` (deneysel)
  oyunun monitörünü DXGI Desktop Duplication ile çoğaltıp pencere bölgesini GPU'da kırpar; overlay
  `WDA_EXCLUDEFROMCAPTURE` ile yakalamadan hariç tutulur (aksi halde GarlyFG kendi çıktısını yakalardı) — bu yüzden
  OBS gibi kayıt yazılımları da üretilen kareleri görmez. Overlay hariç tutulsa da her sunumda pencere bölgesini
  "kirli" işaretlediği için yeni oyun karesi, pencerenin **tüm piksellerinin** önceki oyun karesiyle GPU'da
  karşılaştırılmasıyla tanınır (tek bir bayrak geri okunur); `fg_testwindow --tiny` ile yalnız 6x6 piksellik bir
  karenin hareket ettiği sahnede de 30/30 FPS yakalanır. Ölçüm (fg_testwindow, 200 Hz): 3x/60 → 180.1 FPS
  (WGC 179.5); 2x/30 → 60.1 FPS (WGC 60.0). **Kayıt:** DXGI kipinde overlay ekran yakalamadan hariç olduğu için OBS /
  Xbox Game Bar üretilen kareleri kaydedemez — bu yöntemin doğası (aksi halde GarlyFG kendi çıktısını yakalardı);
  arayüz ve komut satırı bunu uyarır, kayıt için WGC kullanın. Yakalama arka ucu arayüzde gelişmiş ayar "Yakalama". Monitör başka bir GPU'ya
  bağlıysa otomatik olarak WGC'ye düşer. Panel ve özet **HAGS** (donanım hızlandırmalı GPU zamanlama) durumunu da
  sürücüden okuyup gösterir.
- **Nöral iyileştirme (deneysel, varsayılan kapalı)** — gelişmiş ayar "Nöral iyileştirme", `--neural on`: üretilen
  kareyi küçük bir artık CNN düzeltir (girdi: ara kare + iki gerçek kare, 9 → 16 → 16 → 3 kanal, 3683 parametre).
  Ağırlıklar `tools/nn/train_refine.py` ile sentetik sahnelerde (tohum 100+, 640x360 / 960x540 / 1280x720) PyTorch'ta
  eğitilip `src/nn/refine_weights.inc` olarak koda gömülür; veri `fg_imgtool nndata`. GPU'da iki compute geçişi
  (ağırlıklar constant buffer'da), CPU'da aynı hesap (CPU = GPU). Eğitimde görülmeyen tohumda (fg_quality, seed 7)
  sonuç karışık: 960x540 objects +1.0, fast +0.4, pan ±0, rotate −1.4 dB; 1280x720 objects −0.7, pan +0.4, fast +0.5,
  rotate −2.0 dB. Maliyet ara kare başına 1080p +1.7 ms, 4K +7.7 ms. Bu yüzden varsayılan kapalı; SDR'de ve
  Performans dışı ön ayarlarda çalışır.
- **Çift GPU** (arayüzde gelişmiş ayar "FG GPU'su", `--adapter N|warp`): ara kareler monitörü sürmeyen ikinci
  bir GPU'da üretilebilir (ör. oyun RTX'te, GarlyFG ikinci kartta veya iGPU'da). WGC kare havuzu doğrudan FG
  GPU'sunda oluşturulur, GPU'lar arası kopyayı Windows yapar; overlay'i DWM bileştirir. DXGI çoğaltma monitörün
  GPU'sunda olmak zorunda olduğundan bu durumda otomatik olarak WGC'ye düşer. Panel "Ekran GPU'su" satırında ve özet
  "çift GPU (ekran: …)" ile durumu gösterir; HAGS ekranı süren GPU'dan okunur. İşlevsel test (ikinci cihaz olarak
  WARP yazılım işleyicisi, 640x360, Performans): 30 → 60 FPS, ara kare WARP'ta ~24 ms. Gerçek ikinci GPU ile
  performans testi henüz yapılmadı.
- **Ultra düşük gecikme / ekstrapolasyon** (arayüzde Gecikme = "Ultra (tahmin)", `--latency ultra`): gerçek kare
  gelir gelmez gösterilir, üretilen kareler son iki karenin hareketinden **ileriye tahmin** edilir (t = 1 + k/m).
  Bir sonraki gerçek kare beklenmediği için yaklaşık bir ara kare aralığı kazanılır; bedeli, tahminin yön
  değişimlerinde ve açığa çıkan bölgelerde enterpolasyondan zayıf olmasıdır (delikler en yeni karenin arka planından
  doldurulur). Kalite (`fg_quality --extrapolate`, D3D11, 2x, son kareyi tekrarlamaya karşı): objects 36.86 dB (28.17),
  pan 39.57 (23.02), rotate 36.05 (25.88), fast 29.61 (19.11). Gerçek karenin ekrana çıkışı (uygulama içi, 200 Hz):
  60 FPS'te 6.6–6.9 → 0.5–2.1 ms, 30 FPS'te 13.3–14.3 → 6.7–8.2 ms; simülasyon (`fg_pacing --extrapolate`): 30 FPS
  41.7 → 24.2 ms, 60 FPS 23.0 → 14.3 ms, kare düzeni aynı. Tam beyaz flaş sahne kesmesi sayıldığı için
  modları ayırt etmez; `fg_testwindow --flash-patch` (ortada 64x64 kare) ile harici ölçüm (2x, 60 FPS, oyun tek başına
  18.1 ms): Ultra 25–27, Düşük 35–40, Dengeli 39.6, Akıcı 41.2 ms.
- **HDR** (`--hdr auto|on|off`, varsayılan: monitörde Windows HDR açıksa): yakalama (WGC / DXGI
  `DuplicateOutput1`), iç kare dokuları, ara kare ve overlay swap chain scRGB'de (FP16, doğrusal, 1.0 = 80 nit)
  çalışır; parlak noktalar SDR'ye sıkıştırılmaz. Hareket araması için luma PQ (ST 2084) eğrisiyle algısal alana
  çevrilir, böylece tüm eşikler SDR'deki gibi çalışır. `fg_quality --hdr` sentetik sahneleri parlak noktaları
  640 nit'e kadar genişletilmiş HDR'a çevirip FP16 yolundan geçirir ve PQ alanında ölçer (D3D11, dengeli, 2x):
  objects 38.89 dB (karışım 36.40), pan 46.68 (30.33), rotate 38.97 (32.16), fast 34.41 (24.69), kesmeler 5/5.
  Canlı (`--hdr on`, SDR monitörde zorlanarak): WGC 3x/60 → 178.4 FPS, DXGI 2x/30 → 60 FPS. Gerçek bir HDR
  monitör + HDR oyunla deneme henüz yapılmadı.
- **Ekrana çıkış gecikmesi:** panel ve komut satırı, gerçek karenin hangi tazelemede ekrana çıktığını overlay
  swap chain'inin DXGI kare istatistiklerinden (`GetFrameStatistics`, SyncQPCTime) okuyup "ekran" gecikmesi olarak
  gösterir — DXGI kipinde de ölçülebilir (harici `fg_latency` orada hariç tutulan overlay'i göremez). Ölçüm (2x/60,
  200 Hz, GDI test penceresi): harici fg_latency temel 14.8 ms, WGC ile 25.5 ms (+10.7 ms); iç ölçüm WGC 6.2–6.9 ms
  (WGC zaman damgası yerel gösterimden ~4 ms sonra), DXGI 7.0–8.6 ms (DXGI zaman damgası = masaüstünün sunum anı,
  yani doğrudan eklenen gecikme).
- **HUD / altyazı koruması** (varsayılan açık, arayüzde gelişmiş ayar "HUD koruma", `--hud-protect off`):
  iki gerçek karede değişmeyen ve çevresi hareket ederken "hareketsiz" açıklaması yerel hareketten açıkça daha iyi
  olan pikseller yerinde tutulur; hareket eden örnekler bu piksellerden alınmaz (HUD'un dünyayla sürüklenmesi /
  bulaşması önlenir). Mini harita gibi opak bölgeler için `--hud x,y,g,y` (pencerenin yüzdesi, en fazla 4) o bölgeyi
  her zaman sabit tutar. Ölçüm (fast sahnesi, sabit HUD + altyazı benzeri metin): HUD PSNR 21.4 → 25.0 dB,
  sahne geneli +0.5 dB; kaydırmada −0.16 dB. Maliyet: 1080p'de ölçülemez, 4K'da ~0.45 ms. **Patent notu:**
  "değişmeyen bölgede sıfır vektör / sabit karışım" fikri TV kare hızı dönüştürme (MEMC) alanında bilinen ve
  patentlenmiş yaklaşımlara benzer (ör. JP4620163B2, US8446524B2); hukuki inceleme yapılmadı — ticari dağıtım
  öncesi bir patent uzmanına danışın. Özellik kapatılabilir.
- **Hızlı hareket fallback'i** (gelişmiş ayar, `--fallback off|normal|high`, varsayılan kapalı): blok başına güven
  (eşleşme maliyeti 0.03 → 0.08 arasında 1 → 0, ileri/geri tutarsız ise ×0.5); güvenin düşük olduğu yerde ara kare
  en yakın gerçek kareye `(1 − güven) × güç` kadar yaklaşır — hareket kestirilemeyen bölgede hayalet yerine hafif
  takılma. Sentetik ölçütte PSNR'ı düşürdüğü için (Normal: objects −0.5, fast −0.8 dB) varsayılan kapalıdır; çok hızlı
  oyunlarda hayalet görülürse açın. Tüm kare çökerse (sahne kesmesi) FG zaten o çift için en yakın kareyi gösterir.
- Hata ayıklama: `GARLYFG_OVERLAY_DEBUG=1` overlay'i kırmızıya boyar (ekranda olduğunu doğrulamak için).

Oyun olmadan test etmek için `fg_testwindow` sahte bir "oyun" penceresi açar:

```powershell
build\bin\fg_testwindow.exe --fps 30 --scene objects
build\bin\garlyfg.exe --capture "GarlyFG Test" -m 2
```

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
| `fg_testwindow` | Sentetik sahneyi sabit (isteğe bağlı titreşimli) FPS'te oynatan test "oyun" penceresi — oyun modu testi için; `--flash N` gecikme ölçümü için |

## Ölçümler (RTX 3080 Ti, 0.1.0)

Kalite (960x540, `fg_quality`, dengeli, D3D11): GarlyFG'nin naif karışıma göre PSNR kazancı — kaydırma +18 dB,
hızlı hareket +10 dB, dönme +7.5 dB, nesneler +5 dB; sahne kesmeleri 5/5 algılandı. CPU ve D3D11 sonuçları 52–61 dB eş.

| Sahne | v0.3 PSNR | Hareket v2 (Faz 4) | **+ Hızlı hareket / kenar (Faz 6)** | Kenar PSNR | Titreme |
|---|---|---|---|---|---|
| objects | 34.91 dB | 35.94 dB | **36.03 dB** | 30.16 → 30.81 dB | 2.56 → 2.26 |
| pan | 40.91 dB | 42.97 dB | **43.08 dB** | 36.78 → 38.67 dB | 1.27 → 0.88 |
| rotate | 29.84 dB | 35.06 dB | **35.10 dB** | 26.00 → 29.27 dB | 2.36 → 1.22 |
| fast | 30.28 dB | 30.29 dB | **31.78 dB** | 25.49 → 26.48 dB | 1.87 → 1.34 |

**Kenar yumuşatmalı sahneler (Faz 9b):** sentetik sahneler artık 2x2 süper örneklemeyle çizilir (oyunlar AA/TAA
kullanır; eski kenar yumuşatmasız çizimde her alt piksel kaymasındaki merdiven deseni hiçbir ara karenin
kaçınamayacağı bir hataydı). `fg_quality --aliased` eski çizimi kullanır. Aynı AA sahnelerde v0.3 (Faz 3) ile
karşılaştırma (D3D11, dengeli, 2x):

| Sahne | v0.3 PSNR | **Şimdi** | v0.3 titreme | **Şimdi** | Değişim |
|---|---|---|---|---|---|
| objects | 37.69 dB | **40.70 dB** | 2.02 | **1.56** | −%23 |
| pan | 41.62 dB | **43.64 dB** | 1.20 | **0.81** | −%33 |
| rotate | 30.86 dB | **39.83 dB** | 2.01 | **0.79** | −%61 |
| fast | 30.25 dB | **32.80 dB** | 1.85 | **1.21** | −%35 |

Titreme ölçütü ardışık ara karelerin hata farkıdır (`|e1 − e0|`), pratikte hata büyüklüğüyle orantılıdır; −%40
hedefine rotate dışında ulaşılamadı. Denenip elenenler: piksel başına Lucas–Kanade, maske duyarlı seçim penceresi,
3x3 seçim penceresi, tau değişimi, tam çözünürlüklü akış (hepsi etkisiz/zararlı). Kazandıranlar: Lanczos-3 renk
örnekleme (objects +0.85 dB) ve seviyeye göre büyüyen kurtarma kapsamı (±64 px, fast +0.6 dB).

Faz 7'den itibaren sahnelere alt ortada arkasında dünya görünen altyazı benzeri metin eklendi (HUD ölçümü);
bu yüzden kaydırma / hızlı sahne PSNR'ları önceki tabloyla birebir karşılaştırılamaz (pan 42.03, fast 31.21 →
HUD koruması ile 41.87 / 31.71 dB). `fg_quality` artık "HUD" sütununda sabit katmanlardaki PSNR'ı da gösterir.

Kalite ön ayarında dönme 26.65 → 33.65 dB (tam çözünürlüklü akış periyodik dokuda en çok yanılıyordu).
Maliyet: oyun açıkken dönüşümlü A/B (`fg_ab`, 1080p/4K 4x) — fark ölçüm gürültüsünün içinde.

Performans (`fg_bench`, dengeli, GPU senkronize ölçüm, yükleme hariç):

| Çözünürlük | Hareket | Ara kare (her biri) | 4x iş yükü / gerçek kare | (v0.1: 4x) |
|------------|---------|---------------------|--------------------------|------------|
| 1920x1080  | 1.19 ms | 0.53 ms             | **2.78 ms**              | 6.4 ms     |
| 2560x1440  | 1.54 ms | 0.73 ms             | **3.74 ms**              | 10.2 ms    |
| 3840x2160  | 2.85 ms | 1.77 ms             | **8.15 ms**              | 21.8 ms    |

Hızlanmanın kaynakları: aday budama, R16F luma piramidi, A bloğunun yazmaçlarda tutulması + sınır içi hızlı yol,
donanım bilinear örnekleyicili luma (Faz 2). Aşama profili: `fg_bench --stages`.

### Oyun modu ölçümleri (RTX 3080 Ti, 200 Hz ekran)

`fg_testwindow` (1280x720 sahte oyun, `objects` sahnesi) + `garlyfg --capture "GarlyFG Test"`, dengeli kalite,
her senaryo 9 saniye. Pencere başlığı dahil yakalanan alan 1282x752.

| Çarpan | Oyun FPS | Hedef | Ölçülen çıkış | Hareket | Ara kare | Present | Gecikme | Atlanan kare |
|--------|----------|-------|---------------|---------|----------|---------|---------|--------------|
| 2x | 30 | 60 | **60.1 FPS** | 1.8 ms | 0.8 ms | 0.17 ms | 20 ms | 0 / 252 |
| 3x | 30 | 90 | **90.0 FPS** | 1.8 ms | 0.9 ms | 0.13 ms | 28 ms | 0 / 252 |
| 4x | 30 | 120 | **120.1 FPS** | 1.2 ms | 2.9 ms | 0.09 ms | 29 ms | 0 / 251 |
| 2x | 60 | 120 | **119.4 FPS** | 1.7 ms | 0.8 ms | 0.24 ms | 14 ms | 2 / 496 |
| 3x | 60 | 180 | **179.4 FPS** | 1.8 ms | 0.9 ms | 0.09 ms | 16 ms | 1 / 497 |
| 4x | 45 | 180 | **179.1 FPS** | 1.3 ms | 1.0 ms | 0.22 ms | 24 ms | 1 / 375 |
| 2x | 30 ±%15 titreşim | ~60 | **59.8 FPS** | 1.8 ms | 0.8 ms | 0.19 ms | 25 ms | 10 / 250 |
| 4x | 30 ±%15 titreşim | ~120 | **117.4 FPS** | 1.0 ms | 1.0 ms | 0.13 ms | 40 ms | 15 / 246 |

- Gecikme = gerçek karenin oyunda çizilmesinden ekrana çıkmasına kadar geçen süre (interpolasyon gereği
  ara kareler bir sonraki gerçek kareyi bekler; pacer kuyruğu dahil).
- **4x / 60 FPS** (hedef 240) ekranın 200 Hz yenilemesini aştığı için GarlyFG uyarı verir; DWM fazla kareleri atar.
- **NVIDIA arka plan sınırının etkisi** (aynı test, 2x / 30 FPS):

  | "Arka Plan Uygulaması Maks. Kare Hızı" | Present | Çıkış | Atlanan kare |
  |---|---|---|---|
  | Açık (30) | 31–33 ms | 30 FPS (hedef 60) | ~her ikinci kare |
  | Kapalı | 0.17 ms | 60 FPS | 0 |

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

- ✅ Oyun penceresi yakalama + overlay sunum + FramePacer (oyun modu)
- ✅ Shader önbelleği, HUD / altyazı koruması, hedef FPS, ekstrapolasyon, HDR, çift GPU (ayrıntı: CHANGELOG)

## Sürüm, CI ve paket

- Sürüm: **1.0.0-rc1** — değişiklikler `CHANGELOG.md`'de.
- GitHub Actions (`.github/workflows/ci.yml`): her push'ta Windows'ta (MSVC) derlenip ctest çalıştırılır; GPU'suz
  sunucuda D3D11 testleri WARP yazılım işleyicisinde koşar.
- Sürüm henüz yayınlanmadı (etiket / GitHub Release yok).
- Paket: `powershell -ExecutionPolicy Bypass -File scripts\package.ps1` → Release derleme + testler +
  `dist\GarlyFG-<sürüm>-win64.zip` (garlyfg.exe, tools\, README, CHANGELOG).
- Üçüncü taraf kod kullanılmadı (FSR3 / Lossless Scaling kodu alınmadı); nöral ağırlıklar bu projenin kendi
  eğitim betiğiyle sentetik sahnelerde üretildi. PyTorch yalnızca çevrimdışı eğitimde kullanılır.

## Lisans

Henüz bir lisans seçilmedi.
