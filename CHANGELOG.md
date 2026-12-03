# Değişiklik günlüğü

## Geliştirmede (yayınlanmadı)

### Oyun modu: doğruluk ve kararlılık
- **Ekrana uyarla / Hedef FPS çöküşü düzeltildi**: oran oyunun kare aralığından (yakalama zaman damgaları) hesaplanır,
  GarlyFG'nin işleme hızından değil; gerçek kare başına sunumlar ölçülen sunum maliyetine göre kaynak aralığına
  sığdırılır. Önceden ekran kartı doluyken oran 8x'e kilitlenip oyun 4 FPS'e düşüyordu (The Last of Us). RDR2:
  63 → 186 / 200 FPS, oran 2.7–3.5x, 12.5 ms.
- **Başlangıçta / takılmadan sonra gecikme birikmesi giderildi**: eski yakalama karesi (havuz dolarken yeni kareler
  düşmüş) yerine kısa süre yenisi beklenir; uzun boşluktan sonraki gerçek kare ara karesiz gösterilir; ilk kare
  aralığı ölçümü takılmayı benimsemez (önceden ~6 sn'de toparlanıyordu). RDR2 10 aç / kapat: 3. saniyeden sonra
  gecikme ≤ 13.5 ms.
- **Gizli overlay telemetrisi**: oyun önde değilken çıkış FPS'i 0, ekran gecikmesi "gizli" (önceden 140 FPS ve donmuş
  166.9 ms gösteriyordu); CLI özetleri gizli saniyeleri ortalamaya katmaz.
- **Tek oturum**: aynı pencereye ikinci oyun modu oturumu (başka bir GarlyFG ya da `garlyfg-cli`) açık hatayla
  reddedilir; ikinci `garlyfg.exe` açık olanı öne getirip kapanır.
- **Küçültülmüş oyun**: pencere listesinde "küçültülmüş" etiketiyle görünür; oyun modu pencere geri açılana kadar
  bekler (önceden 146x28 boyutunda yeniden başlıyor, 10 sn sonra yanıltıcı "özel tam ekran" hatası veriyordu).
- **Ultra (tahmin)** belirgin hızlı dönüşlerde o anlık ara kareye geçer (tahmin hızlı dönüşte yırtılıyordu).
- "Sunum … ms" uyarısı oturum başına bir kez (3 sn sürerse) ve sabit bir FPS sınırı önerisiyle verilir.

### Ölçüm ve kararlılık
- `fg_quality` korpusta "kenar şeridi (dış 32 px)" PSNR'ı yazar; `--set anahtar=değer` ile parametre taraması.
- **Bellek sızıntısı giderildi**: overlay gizliyken (oyun önde değil) kareler GPU'ya gönderilip hiç sunulmuyordu;
  süreç belleği dakikada ~0.6 MB büyüyordu. Artık gizliyken kare işlenmez (oyun FPS'i sayılmaya devam eder).
- `fg_record --screen`: pencerenin üstünde monitörde görüneni (GarlyFG overlay'i ve sayacı dahil) kaydeder.
- `--measure-fps` (oyunun kendi FPS'i) bağımsız flip ile sunan oyunlarda düşük okuyordu: The Outlast Trials 60 FPS
  sınırda 35–58 FPS (Windows'un DXGI Present olayları 60.1/sn). Ölçüm sırasında oyunun köşesine görünmez, sürekli
  sunan bir katman konur (oyun modundaki gibi DWM birleştirmesi): artık 59.4–60.2 FPS.
- İlk oyun modu açılışında gölgelendirici derlemesi (15–20 sn) artık program açılırken arka planda önbelleğe yapılır.

### Arayüz ve kullanım
- **Kısayollar değiştirilebilir**: Ayarlar → Kısayollar (Frame Gen aç/kapat, çarpan, sayaç; kapatılabilir); başka bir
  programın tuttuğu kısayol işaretlenir. `kisayol_*` anahtarlarıyla saklanır, oyun profilleri değiştirmez.
- Telemetri ayar değişikliğinde sıfırlanmaz: oturum sürer, değişiklik olay olarak yazılır, kare sayaçları toplanır.
- FPS sayacı pencereli oyunda başlık çubuğuna değil istemci alanına yerleşir.
- `--help` düzeltildi (gecikme varsayılanı `auto`; `--measure-fps`, `--max-ratio`, kısayolların yalnız arayüzde olduğu);
  `--diag` HDR durumunu ayrı satırda yazar; nöral iyileştirmenin açıklaması maliyetini söyler.

### Test
- Kare zamanlayıcısı için kapalı döngü birim testleri (yavaş sunumda oranın tırmanmaması, yavaş ilk sunumlar,
  takılma, eski kare); yardım metni ile `parseCli` karşılaştırması; kısayol testleri.
- `fg_unit_tests --filter / --exclude`; ctest'te `unit` (hızlı, ~1 sn, etiket `fast`) ve `unit_gpu` (D3D11 / game3d,
  etiket `slow`) ayrı: `ctest -L fast`.

### Arayüz
- **Terminal arayüzü yerine pencereli arayüz** (Win32 + Direct2D / DirectWrite; ek kütüphane yok). OCCT'nin renk
  paleti: neredeyse siyah yüzeyler, açık gri yazı, kırmızı (#FF002B) vurgu; Windows 11'de koyu başlık çubuğu.
- Sayfalar: **Oyun Modu** (pencere listesi, önerilen oyun, tek tık başlat / çift tık; çalışırken gerçek / çıkış FPS,
  kare oranı, gecikme kutucukları, 60 sn FPS ve GPU iş yükü grafikleri, ayrıntılar, hızlı ayarlar, DURDUR, bu oyunda
  otomatik başlat), **Ayarlar** (açıklamalı satırlar, seçici / açılır liste / anahtar), **Profiller**, **Demo ve
  Test** (gerçek piksellerle önizleme, gerçek / üretilmiş kare etiketi, benchmark, kalite testi), **Sistem** (GPU
  kartları, kurulum önerileri, tanı raporu), **Günlük**.
- İlk açılışta Sistem sayfası (kurulum önerileri) açılır. Boştayken saniyede 2 çizim (CPU ~%0.6), oyun modunda 4;
  pencere gizliyken çizilmez.
- `garlyfg.exe` artık konsol penceresi açmaz; `garlyfg-cli.exe` aynı programın konsol sürümüdür (komut satırı
  modları ve betikler için). Uygulama simgesi ve sürüm bilgisi eklendi.
- `--ui-test` her sayfanın ekran görüntüsünü `%TEMP%\garlyfg_ui\*.png` olarak yazar (test penceresi açıksa oyun
  modu ve telemetri sayfaları da).
- **Demo ve Test sayfası kaldırıldı**, yerine **Telemetri**: oyun modu saniyede bir ölçülür (son bir saat); çıkış /
  oyun FPS, kare süresi + en uzun aralık, GPU iş yükü + bütçe, gecikme + ekrana çıkış, present grafikleri; şimdi /
  min / ort / maks sensör tablosu; çıkış FPS dağılımı (medyan, %5 / %1 düşük); oturum zaman çizelgesi (akış ölçeği
  değişimi, sahne kesmesi, kurtarma); 1 dk / 5 dk / 30 dk / tümü; CSV dışa aktarma. Benchmark ve kalite testi
  `fg_bench` / `fg_quality` araçlarında kalır.
- **Sistem sayfasında bilgisayarın parçaları**: işlemci (çekirdek / iş parçacığı, hız), ekran kartları (VRAM, sürücü
  sürümü, Frame Gen uyumu), bellek (kullanım, modüller: yuva, üretici, parça no, hız), anakart ve BIOS, diskler
  (NVMe / SATA / USB, SSD / HDD), monitörler (çözünürlük, Hz), Windows sürümü / derlemesi, HAGS / HDR / VRR. Kayıt
  defteri, SMBIOS, disk sorguları, ekran yapılandırması ve DXGI ile; yönetici izni gerekmez.

### FPS sayacı
- **Yeni yazı tipi**: oyun içi sayaç 3x5 piksellik bit eşlem yazı yerine DirectWrite ile gerçek, yumuşatılmış yazı
  tipiyle çizilir (Direct2D, oyun modunun D3D11 cihazında bir dokuya; yalnız değerler değişince, saniyede en çok 4
  kez). HDR (scRGB) ekranda 200 nit parlaklıkta.
- **Tam özelleştirme** (Ayarlar → FPS sayacı, gerçek boyutta canlı önizleme): göster, konum, boyut (%75–%250), yazı
  tipi + kalın, değer ve vurgu rengi, arka plan saydamlığı, kontur, tek satır / etiketli liste düzeni, kenar
  boşluğu, gösterilen değerler (çarpan, oyun FPS, çıkış FPS, gecikme, kare oranı, GPU süresi, kare süresi grafiği).
- Sayaç ayarları ve sayacı açıp kapatmak oyun modunu yeniden başlatmadan anında uygulanır
  (`LiveSession::setCounterStyle`). Ayarlar `sayac_*` anahtarlarıyla saklanır; eski dosyalar aynen okunur.

## 1.1.0-rc1 — 2026-11-28 (yayınlanmadı)

30 fazlık planın devamı. Ölçümler RTX 3080 Ti + 200 Hz ekranda, sentetik sahneler 960x540, 2x2 kenar yumuşatmalı.

### Kalite
- **Aday seçiminde zamansal histerezis**: her piksel önceki üretilen karede kullandığı vektöre küçük bir bonus verir;
  hiçbir sahne kaybetmeden pan 2x 43.64 → 43.94, pan 4x 40.40 → 41.12 dB.
- **Hareket kenarında yarım piksel arıtma**: dönme 2x 39.91 → 40.12 dB (kenar +0.21); 1080p maliyeti +0.008 ms.
- Yeni test sahneleri: `veryfast` (100+ px/kare), `hudalpha` (yarı saydam HUD paneli), `fade` (karartma).
- Güncel referans (D3D11, 2x): objects 40.73, pan 43.96, rotate 40.12, fast 32.87, veryfast 26.53, fade 39.11 dB.

### Hız
- **Hareket aramasında GatherRed**: SAD blokları 64 yerine 16 dokuda okunur, hareket tahmini %27–50 hızlı (çıktı aynı).
- Ara kare gölgelendiricisinde ortak gövdeler, daha ucuz Lanczos ağırlıkları.
- Ayrıntılı GPU aşama profili (`fg_bench --stages`), aşama toplamı = toplam süre.

### Oyun modu
- **Güç tasarrufu** (dizüstü / pil): tümleşik GPU'da Performans, daha erken akış düşürme, en çok 120 FPS.
- **Overlay sayacı**: 4 köşe, ölçek, ikinci satır (gecikme ve oran), oyunda **Ctrl+Alt+H** ile göster / gizle.
- **VRR algılama**: `--diag` ve kurulum önerilerinde G-SYNC / FreeSync desteği ve Windows pencereli VRR ayarı.
- Yakalama aktarım maliyeti oturum özetinde ve canlı panelde.
- **Düzeltme**: aynı süreçte oyun modu ikinci kez başlatılınca (kapat / aç) çökme giderildi.

### Arayüz ve belgeler
- Ayar açıklama satırları, oyun profilleri ekranı (`L`: yükle, yaz, oto başlatma, sil).
- `docs/kilavuz.md` kullanıcı kılavuzu; README sadeleşti (ayrıntılar `docs/`); paket kılavuzu içerir.

### Araçlar
- `fg_livecheck`: canlı oyun modunu 9 senaryoda (WGC/DXGI, 2x/3x, ekrana uyarla, Ultra, HDR, kilitli, güç
  tasarrufu, WARP çapraz GPU) otomatik çalıştırıp tablo verir.
- `fg_quality --corpus-dir` toplu korpus raporu ve `--stride 2,3,4` çok adımlı değerlendirme.
- `fg_testwindow --flash-patch`: gecikme modlarını ayırt eden harici ölçüm (60 FPS'te Ultra, Düşük'ten 8–15 ms hızlı).
- `fg_imgtool nndata --scenes all --times`.

### Denenip vazgeçilenler (ölçüldü, kazandırmadı)
- LDS döşemeli ara kare geçişi (%33 yavaş), aday tekilleştirme, renk kılavuzlu seçim penceresi, sert / keskin
  oklüzyon ağırlıkları, ekstrapolasyonda arka plan doldurma, nöral ağın yeniden eğitimi (seed 7'de kazanç yok),
  ayrı sunum iş parçacığı (tek iş parçacıklı döngü zaten ideal çıkışın %99'unda).

### Bilinen eksikler
- Titreme −%40 hedefi yalnız dönmede tuttu (objects −%23, pan −%34, fast −%35, v0.3'e göre).
- Çok hızlı hareket ve yarı saydam HUD'da kazanç sınırlı (oklüzyon / katman ayrıştırma gerekir).
- Gerçek HDR monitör, gerçek ikinci GPU ve gerçek VRR monitörle canlı deneme yapılmadı.
- Lisans henüz seçilmedi.

## 1.0.0-rc1 — 2026-11-28 (yayınlanmadı)

20 fazlık geliştirme planının sonucu. Ölçümler RTX 3080 Ti + 200 Hz ekranda, sentetik sahneler 960x540,
2x2 kenar yumuşatmalı (ayrıntılar README'de).

### Kalite
- **Hareket tahmini v2** (Faz 4): komşu medyanı düzgünlük cezası + medyan aday (dönme +5 dB).
- **Lanczos-3 renk örnekleme** (Faz 4 / eksik giderme): ince çizgiler yarım piksel kaymada bulanıklaşmaz.
- **Hızlı hareket kurtarma araması** (Faz 6): kaba seviyelerde kaybolan küçük hızlı nesneler; GPU'da işbirlikli
  arama (fast +1.5 dB), kapsam en az ±64 px.
- **Çerçeve kenarı disoklüzyonu** (Faz 6), **HUD / altyazı koruması** (Faz 7, HUD bölgesi +3.6 dB),
  **zamansal akış yumuşatma** (Faz 9).
- **Güven tabanlı fallback** (Faz 8, isteğe bağlı) ve **deneysel nöral iyileştirme** (Faz 16, kapalı).
- v0.3'e göre (AA sahneler): objects 37.69 → 40.70, pan 41.62 → 43.64, rotate 30.86 → 39.83, fast 30.25 → 32.80 dB.

### Kare hızı ve gecikme
- **Ekrana uyarla / hedef FPS** (Faz 10): kesirli çarpan, çıkış = ekran tazelemesi (47 → 200 FPS).
- **Ultra (tahmin) gecikme modu** (Faz 14): ekstrapolasyon, gerçek kare hemen gösterilir.
- Vblank'e kilitli sunum (Faz 11, deneysel), waitable swap chain, ekrana çıkış gecikmesi ölçümü.

### Yakalama ve ekran
- **DXGI Desktop Duplication** (Faz 12): GPU'da tam pencere karşılaştırmasıyla gerçek oyun karesi tanıma,
  overlay yakalamadan hariç; HAGS algılama.
- **HDR** (Faz 13): scRGB FP16 yakalama / işleme / overlay, PQ luma.
- **Çift GPU** (Faz 15): ara kareler monitörü sürmeyen ikinci GPU'da.

### Kullanım ve güvenilirlik
- Oyun profilleri, otomatik başlatma, kurulum önerileri, overlay kare süresi grafiği (Faz 18).
- GPU sıfırlanması / monitör değişiminde otomatik yeniden kurulum, çökme dökümü, `--diag` tanı raporu,
  `fg_soak` dayanıklılık testi (Faz 19).

### Araçlar ve altyapı
- Ölçüm altyapısı v2 (Faz 1): kenar PSNR, titreme, korpus, fg_record / fg_latency / fg_ab.
- `fg_quality --hdr / --extrapolate / --neural / --aliased`, `fg_pacing --refresh / --target / --extrapolate`,
  `fg_bench --scene`, `fg_imgtool nndata`, `fg_testwindow --tiny`.
- D3D11'siz CPU derlemesi (yalnızca geliştirme / test), GitHub Actions (Windows), sürüm paketi betiği (Faz 20).

### Bilinen eksikler
- Platform: yalnızca Windows 10/11 (Linux / Vulkan desteği planlanmıyor).
- Gerçek HDR monitör ve gerçek ikinci GPU ile canlı deneme yapılmadı.
- Lisans henüz seçilmedi.
