# GarlyFG — Oyun modu ayrıntıları

> README'den taşındı (Oturum 6). Kullanıcı kılavuzu: [kilavuz.md](kilavuz.md).


GarlyFG, seçilen oyun penceresini **Windows.Graphics.Capture** ile yakalar, ara kareleri GPU'da üretir ve
oyunun tam üstündeki **tıklama geçirgen** bir overlay penceresinde (DirectComposition) FramePacer
zamanlamasıyla sunar. Yakalama, üretim ve sunum aynı D3D11 cihazında çalışır; CPU'ya kopya yoktur.

```powershell
build\bin\garlyfg.exe                                   # arayüz: Oyun Modu sayfası → pencere seç → BAŞLAT
build\bin\garlyfg-cli.exe --list-windows                    # yakalanabilir pencereler
build\bin\garlyfg-cli.exe --capture "oyun adı" -m 2         # arayüzsüz oyun modu (Ctrl+C ile dur)
build\bin\garlyfg-cli.exe --capture "oyun adı" -m auto      # ekrana uyarla: çıkış = ekran tazelemesi
build\bin\garlyfg-cli.exe --capture "oyun adı" --target 120 # sabit 120 FPS çıkış (kesirli çarpan)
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

  Oran **oyunun kare aralığından** (yakalama zaman damgaları) hesaplanır, GarlyFG'nin kendi işleme hızından değil;
  ayrıca gerçek kare başına sunumlar kaynak aralığının ~%85'ine sığacak kadar sınırlanır (sunum maliyeti ölçülür).
  Eski sürümde ekran kartı doluyken her sunum 4–14 ms sürüyor, döngü geride kalıyor, oran bununla birlikte 8x'e
  tırmanıp oyunu 4 FPS'e düşürüyordu (The Last of Us Part I, 2026-12-01). Red Dead Redemption 2'de (2026-12-03,
  1080p, 200 Hz): oyun 63 FPS → çıkış 186 FPS, oran 2.7–3.5x, gecikme 12.5 ms.

- **Takılmadan sonra**: oyun ya da GarlyFG takıldığında (ör. ilk sunumların yüzlerce ms sürmesi) yakalama havuzu
  dolar ve en yeni kare bile eski kalır. Bu kare 2 kare süresi + 10 ms'den eskiyse kısa bir süre yenisi beklenir;
  4 kare aralığından uzun bir boşluktan sonraki gerçek kare ara karesiz gösterilir ve kare aralığı tahmini bozulmaz.
  RDR2'de 10 aç / kapat: oyun öndeyken her oturumda 3. saniyeden sonra gecikme ≤ 13.5 ms, 1x saniyesi yok.
- **Overlay gizliyken** (oyun önde değil) çıkış FPS'i 0, ekran gecikmesi "gizli" olarak raporlanır.
- **Ultra (tahmin)** belirgin hızlı dönüşlerde (kare başına görüntü genişliğinin %2.5'inden fazla hareket) o anlık
  ara kareye geçer, sakinleşince (%1.5 altı, 8 kare) tahmine döner; tahmin hızlı dönüşte yırtılıyordu.
  `GARLYFG_ULTRA_ALWAYS_PREDICT=1` eski davranış (karşılaştırma için).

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
  18.1 ms): Ultra 25–27, Düşük 35–40, Dengeli 39.6, Pürüzsüz 41.2 ms.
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

Oyun olmadan test etmek için `fg_testwindow` bir test oyunu açar (3B sahne GPU'da; HUD, efektler, gece, son işlem,
takılmalar; ayrıntı ve tuşlar: `kilavuz.md` bölüm 10). Eski 2B sahneler `--scene` ile kalır:

```powershell
build\bin\fg_testwindow.exe --fps 30 --scene objects
build\bin\garlyfg-cli.exe --capture "GarlyFG Test" -m 2
```

## Oyunun kendi FPS'ini ölçmek (`--measure-fps`)

`garlyfg-cli --measure-fps "oyun" --seconds 10` GarlyFG kapalıyken oyunun FPS'ini yakalama zaman damgalarından sayar.
Ölçüm sırasında oyunun sol üst köşesine 64x64, tamamen saydam ve her yenilemede sunan bir katman konur: oyun bağımsız
flip ile sunarken Windows.Graphics.Capture kareleri eksik görüyordu (The Outlast Trials, 60 FPS sınır: 35–58 okundu,
DXGI Present olayları 60.1/sn). Katman, oyun modundaki overlay gibi DWM birleştirmesini zorlar; taban böylece oyun
moduyla aynı koşulda ölçülür (59.4–60.2). Bağımsız flip'ten çıkmanın kendi maliyeti bu tabanda yoktur; Outlast'ta ETW
ile GarlyFG kapalı 60.1, açık 60.0 Present/sn ölçüldü.
