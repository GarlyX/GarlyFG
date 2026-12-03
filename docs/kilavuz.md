# GarlyFG Kullanıcı Kılavuzu

GarlyFG, oyunun iki gerçek karesi arasındaki hareketi tahmin edip aralarına yapay kareler üretir ve bunları oyunun
üstündeki şeffaf bir pencerede (overlay) gösterir. Oyuna kod enjekte etmez; oyun penceresini Windows'un ekran yakalama
arayüzüyle okur. DirectX 11 destekleyen her ekran kartında (NVIDIA, AMD, Intel) çalışır.

## 1. Gereksinimler

- Windows 10 1903 veya daha yeni, ya da Windows 11 (64 bit).
- DirectX 11 (Feature Level 11_0) destekli ekran kartı.
- Oyun **pencereli** veya **kenarlıksız tam ekran** çalışmalı; özel (exclusive) tam ekran yakalanamaz.
## 2. Kurulum

1. `GarlyFG-<sürüm>-win64.zip` dosyasını bir klasöre açın.
2. `garlyfg.exe`'yi çalıştırın (çift tık). Kurulum veya yönetici yetkisi gerekmez.
3. İlk açılışta **Sistem** sayfası açılır: ekran kartları ve kurulum önerileri (HAGS, VRR, önerilen FPS sınırları).
   Öneriler her zaman Sistem sayfasındadır.

`garlyfg-cli.exe` aynı programın konsol sürümüdür (komut satırı ve betikler için, bölüm 7). `tools\` klasöründeki
`fg_*.exe` araçları test ve ölçüm içindir; normal kullanımda gerekmez.

## 3. Hızlı başlangıç

1. `garlyfg.exe` açıkken oyunu başlatın (pencereli / kenarlıksız).
2. Oyundayken **Ctrl+Alt+G**'ye basın: Frame Gen o anda öndeki pencereye uygulanır. Tekrar basınca kapanır.
3. Alternatif: GarlyFG'de **Oyun Modu** sayfasında listeden oyun penceresini seçin → **OYUN MODUNU BAŞLAT** (ya da
   pencereye çift tıklayın). Oyuna benzeyen pencere "ÖNERİLEN" etiketiyle işaretlenir.
4. Overlay'in sol üstünde `2x 60>120 FPS` gibi bir sayaç görünür: çarpan, oyunun gerçek FPS'i ve ekrana giden FPS.
   Oyun Modu sayfası çalışırken gerçek / çıkış FPS'ini, kare oranını, gecikmeyi, FPS ve GPU iş yükü grafiklerini
   gösterir; **DURDUR** oyun modunu kapatır.

### Arayüz sayfaları

GarlyFG penceresinin solunda sayfalar bulunur:

| Sayfa | İçerik |
|---|---|
| Oyun Modu | Pencere seçimi ve başlatma; çalışırken canlı sayılar, grafikler, ayrıntılar, hızlı ayarlar, durdurma |
| Ayarlar | Temel ve gelişmiş ayarlar (bölüm 4), her birinin açıklamasıyla; oyun içi FPS sayacının tasarımı (bölüm 4.1) |
| Profiller | Oyun profilleri ve otomatik başlatma (bölüm 6) |
| Telemetri | Oyun modu ölçümleri: saniyede bir örnek, son bir saat. Çıkış / oyun FPS, kare süresi ve en uzun aralık, GPU iş yükü ve bütçe, gecikme, present grafikleri; şimdi / min / ort / maks tablosu; çıkış FPS dağılımı (medyan, %5 ve %1 düşük); oturum zaman çizelgesi ve olaylar; 1 dk / 5 dk / 30 dk / tümü aralığı; CSV dışa aktarma |
| Sistem | Bilgisayarın parçaları (işlemci, ekran kartları ve sürücü sürümü, bellek modülleri, anakart / BIOS, diskler, monitörler, Windows), kurulum önerileri, tanı raporu |
| Günlük | Son 500 olay; hatalar kırmızı, uyarılar sarı |

Pencerenin altındaki durum çubuğu son olayı gösterir. Ctrl+Tab sayfalar arasında geçer, F5 pencere ve profil
listelerini yeniler.

Öneri: oyunda bir FPS sınırı koyun ve V-Sync'i kapatın. 144 Hz ekranda 2x için 72, 3x için 48, 4x için 36 FPS gibi
(ekran tazelemesi / çarpan). "Ekrana uyarla" çarpanında sınır şart değildir ama sabit FPS daha akıcıdır.

## 4. Ayarlar

**Ayarlar** sayfasında her ayarın yanında açıklaması ve seçicisi vardır; değişiklik anında uygulanır (oyun modu
çalışıyorsa yeni ayarlarla yeniden başlar). "Gelişmiş" bölümü **Göster** anahtarıyla açılır. Çarpan, Kalite, Gecikme
ve FPS sayacı Oyun Modu sayfasındaki **Hızlı ayarlar**'da da bulunur. Ayarlar `%APPDATA%\GarlyFG\ayarlar.ini`
dosyasına kendiliğinden kaydedilir.

| Ayar | Seçenekler | Ne işe yarar |
|---|---|---|
| Çarpan | 2x, 3x, 4x, Ekrana uyarla | Gerçek kare başına gösterilen kare. "Ekrana uyarla" çıkışı monitör tazelemesine sabitler (ör. 47 FPS → 200 Hz = 4.26x). Ekran kartı oyunla doluyken (sunum yavaş, çok sayıda düzensiz kare) tazelemenin yarısına iner, rahatlayınca geri döner. Oran oyunun kendi kare aralığından hesaplanır ve sunumlar yavaşsa (GPU dolu) kendiliğinden düşer; eski sürümde The Last of Us'ta oran 8x'e kilitlenip çıkış 16 FPS'e çöküyordu. Red Dead Redemption 2'de (2026-12-03, 63 FPS oyun): 186 / 200 FPS çıkış, 2.7–3.5x, gecikme 12.5 ms. |
| Kalite | Performans, Dengeli, Kalite | Hareket tahmininin ayrıntısı. Performans en ucuz; tümleşik GPU'larda önerilir. |
| Akış ölçeği | Otomatik, %100, %50, %25, %12.5 | Hareket çözünürlüğü. Otomatik: GarlyFG'nin GPU işi oyunun kare süresinin %80'ini geçerse düşürür. |
| Gecikme | Otomatik, Düşük, Dengeli, Pürüzsüz, Ultra (tahmin) | Otomatik (varsayılan) / Düşük / Dengeli / Pürüzsüz: ara kare, iki gerçek karenin arası; görüntü temiz, gecikme oyunun kare süresiyle büyür (The Last of Us 35–40 FPS: 2x 15–20 ms, 3x 22–30 ms). Pürüzsüz eşit aralık için biraz daha bekletir. Ultra: gerçek kare hemen gösterilir, sonraki kareler ileriye tahmin edilir (ekrana 2–9 ms); hızlı harekette ve tekrarlayan desenlerde (pencere ızgarası, çit) kenarlarda iz / yırtılma bırakabilir. |
| Kesme algıla | Açık, Kapalı | Sahne değişiminde iki ilgisiz kare karıştırılmaz. |
| FG GPU'su | Otomatik, kart listesi | Frame Gen'in çalışacağı ekran kartı. |
| *Gelişmiş:* Güç tasarrufu | Kapalı, Açık | Dizüstü / pil: tümleşik GPU'da Performans, daha erken akış düşürme, en çok 120 FPS çıkış. |
| Hedef FPS (Çarpan "Ekrana uyarla" iken) | Ekran Hz, 60, 90, 100, 120, 144, 165, 240 | Çarpan "Ekrana uyarla" iken çıkış hedefi. Ekran Hz en akıcısı. Daha düşük hedef GPU yükünü azaltır ama titremeyi artırır: overlay Windows'un sabit tazelemesiyle birleştirilir, VRR'den yararlanmaz. |
| *Gelişmiş:* Yakalama | Otomatik (WGC), WGC, DXGI (deneysel) | DXGI'de overlay kayıt yazılımlarında görünmez (OBS üretilen kareleri kaydedemez). |
| *Gelişmiş:* HUD koruma | Açık, Kapalı | Sabit HUD ve altyazılar yerinde kalır. |
| *Gelişmiş:* Hızlı hareket fallback | Kapalı, Normal, Yüksek | Hareket güvenilmezse en yakın gerçek kareye yaklaşır (hayalet yerine takılma). |
| *Gelişmiş:* Nöral iyileştirme | Kapalı, Açık (deneysel) | Küçük bir sinir ağı düzeltmesi; her sahnede kazandırmadığı için kapalı. |

Benchmark ve kalite ölçümü arayüzden kaldırıldı; `tools\fg_bench.exe` ve `tools\fg_quality.exe` ile yapılır.

### 4.1 FPS sayacı

Oyunun üstündeki sayaç (overlay) DirectWrite ile gerçek, yumuşatılmış bir yazı tipiyle çizilir. **Ayarlar → FPS
sayacı (oyun içi)** bölümünde her şeyi değiştirebilirsiniz; sağdaki önizleme sayacı 1080p'deki gerçek boyutunda
gösterir. Oyun modu çalışırken değişiklikler oyundaki sayaca anında uygulanır (oyun modu yeniden başlamaz).

| Seçenek | Değerler |
|---|---|
| Göster | Açık / Kapalı (oyunda Ctrl+Alt+H) |
| Konum | Sol üst, Sağ üst, Sol alt, Sağ alt |
| Boyut | %75 – %250 (1080p'de %100 = 26 px yazı; ekran çözünürlüğüyle ölçeklenir) |
| Yazı tipi | Bahnschrift (varsayılan), Segoe UI, Cascadia Mono, Consolas, Arial, Verdana… (yüklü olanlar) · Kalın |
| Değer rengi / Vurgu rengi | 8 renk; vurgu çarpanı, birimleri ve etiketleri boyar |
| Arka plan | Yok, %30, %60, %85 saydamlık |
| Kontur | Yazının çevresinde koyu çizgi (arka plansız da okunur) |
| Düzen | Tek satır (`3x 49 → 147 FPS`, altında ayrıntılar) veya Liste (her değer etiketiyle ayrı satırda) |
| Kenar boşluğu | 0, 8, 16, 32, 64 px |
| Gösterilenler | Çarpan, Oyun FPS, Çıkış FPS, Gecikme, Kare oranı, GPU süresi, Kare süresi grafiği |

**Varsayılana dön** tüm sayaç ayarlarını ilk hâline getirir. Kare süresi grafiğinde yeşil = hedefte, sarı = 1.2–1.5
kat, kırmızı = takılma. Ayarlar `ayarlar.ini`'de `sayac_*` anahtarlarıyla saklanır ve oyun profillerine de yazılır.

## 5. Kısayollar

| Nerede | Tuş | İşlev |
|---|---|---|
| Oyunda | Ctrl+Alt+G | Frame Gen aç / kapat (öndeki pencere) |
| Oyunda | Ctrl+Alt+M | Çarpanı değiştir (2x → 3x → 4x) |
| Oyunda | Ctrl+Alt+H | Overlay sayacını göster / gizle |
| GarlyFG | Ctrl+Tab / Ctrl+Shift+Tab | Sonraki / önceki sayfa |
| GarlyFG | F5 | Pencere ve profil listelerini yenile |
| GarlyFG | Esc | Açık seçim listesini kapat |

Oyun kısayolları **Ayarlar → Kısayollar**'dan değiştirilebilir (ya da kapatılabilir); değişiklik hemen kaydedilir.
Kısayolu başka bir program kullanıyorsa GarlyFG'nin sol alt köşesinde ve Kısayollar kartında "başka programda"
yazar: başka bir tuş seçin. Kısayollar yalnız pencereli arayüz açıkken çalışır (`garlyfg-cli --capture` ile yok).
GarlyFG ikinci kez açılırsa yeni kopya açık olanı öne getirip kapanır; aynı oyuna ikinci bir oyun modu oturumu
(ör. ayrıca `garlyfg-cli`) açık bir hatayla reddedilir.

## 6. Oyun profilleri ve otomatik başlatma

Oyun modu bir oyunda başlayınca o oyunun ayarları ayrı bir profile kaydedilir
(`%APPDATA%\GarlyFG\profiller\<oyun>.exe.ini`) ve bir dahaki sefere kendiliğinden yüklenir. Oyun modu çalışırken
**Bu oyunda otomatik başlat** anahtarı, o oyun öne geldiğinde Frame Gen'i kendiliğinden başlatır.

**Profiller** sayfası tüm profilleri listeler: **Ayarları yükle** seçili profilin ayarlarını geçerli ayarlar yapar,
**Geçerli ayarları yaz** geçerli ayarları seçili profile yazar, satırdaki anahtar otomatik başlatmayı açar / kapar,
**Profili sil** (onaylayarak) profili siler, **Klasörü aç** profil klasörünü gösterir.

## 7. Komut satırı

Komut satırında `garlyfg-cli.exe` kullanın: konsol programıdır, çıktısı aynı pencerede kalır ve komut bitene kadar
bekler. (`garlyfg.exe` de aynı seçenekleri kabul eder ama pencereli bir program olduğu için kabuk onu beklemez.)

```powershell
garlyfg-cli.exe --list-windows                           # yakalanabilir pencereler
garlyfg-cli.exe --capture "Oyun Adı" -m 3                # arayüzsüz oyun modu, 3x
garlyfg-cli.exe --capture "Oyun Adı" --target refresh    # ekrana uyarla
garlyfg-cli.exe --capture "Oyun Adı" --latency ultra     # en düşük gecikme
garlyfg-cli.exe --capture "Oyun Adı" --counter-pos br --counter-detail on
garlyfg-cli.exe --diag                                   # tanı raporu
garlyfg-cli.exe --help                                   # tüm seçenekler
garlyfg.exe -m 3 -q quality                              # arayüzü bu ayarlarla aç
```

Arayüzsüz oyun modu her saniye bir durum satırı yazar ve sonunda bir özet verir; Ctrl+C ile durur.

## 8. Sorun giderme

| Belirti | Olası neden ve çözüm |
|---|---|
| Çıkış FPS'i düşük, sayaç oyun FPS'ine yakın | En sık neden: ekran kartı oyunla dolu (GPU %85+); Frame Gen'in boş GPU zamanına ihtiyacı var. Oyunda FPS sınırı koyun (gerçek FPS'in ~%85'i) ya da grafik ayarlarını düşürün; sayaçta kırmızı çubuklar çoğalır, uyarı "Sunum … ms sürüyor" der. Diğer neden: NVIDIA Denetim Masası → 3B ayarları → "Arka Plan Uygulaması Maks. Kare Hızı" = Kapalı. Açıksa overlay oyun öndeyken kısılır. Diğer sürücülerde arka plan FPS sınırını kapatın. |
| Gecikme yüksek (oyun 30–50 FPS) | Ara kare bir sonraki gerçek kareyi bekler; gecikme oyunun kare süresiyle büyür (The Last of Us 33 FPS, 3x: ekrana 30 ms). Daha düşük çarpan (2x) gecikmeyi azaltır. Gecikme: Ultra (tahmin) 2–9 ms verir ama görüntüde iz bırakabilir. Oyunun FPS'ini yükseltmek iki sorunu da azaltır. DXGI yakalamada kareler ~5–10 ms geç gelir; WGC daha düşük gecikme verir. |
| Hızlı fare / kamera hareketinde bozulma | Kare başına çok büyük hareket (düşük oyun FPS'inde daha belirgin). Oyun FPS'ini yükseltin (FPS sınırı + daha düşük grafik), Gelişmiş → Hızlı hareket fallback: Normal/Yüksek (bozulma yerine kısa takılma). |
| Oyun modu "başlatılıyor"da bekliyor | Oyun ekran kartını doldururken yeni grafik cihazı açmak NVIDIA uygulama içi kaplamasında (NVIDIA App / ShadowPlay, nvspcap64.dll) 4–9 sn ve daha uzun bekleyebiliyor. GarlyFG cihazı açılışta (oyun başlamadan) hazırlar ve her oyun modunda yeniden kullanır; yine de beklerse bunu bir uyarıyla söyler. Kalıcı çözüm: NVIDIA App > Ayarlar > Uygulama içi kaplama kapalı. |
| Takılma / düzensiz akış | Oyunda sabit bir FPS sınırı koyun, V-Sync'i kapatın. Ayarlar → Gecikme: Pürüzsüz. Windows'ta donanım hızlandırmalı GPU zamanlamasını (HAGS) açın. |
| Oyun yavaşladı | Kalite: Performans, Akış ölçeği: Otomatik. Dizüstünde Güç tasarrufu: Açık. |
| Oyun listede yok / siyah görüntü | Oyunu pencereli veya kenarlıksız tam ekrana alın; özel tam ekran yakalanamaz. Küçültülmüş pencereler listelenmez. |
| Oyun modu "GPU kaynakları hazırlanıyor"da bekliyor | İlk çalıştırmada (ve her güncellemeden sonra) gölgelendiriciler derlenir: yaklaşık 15–20 sn, oyun açıkken biraz daha uzun. Sonraki açılışlar önbellekten 1–2 sn sürer. |
| Oyun modu "ilk kare bekleniyor"da kalıyor | Oyun kare göndermiyor: büyük olasılıkla özel (exclusive) tam ekran. Oyunun görüntü ayarından "Kenarlıksız pencere" / "Pencereli tam ekran" seçin (RDR2: Grafik → Ekran türü). |
| Oyun modu bir adımda 10 sn'den uzun kalıyor | Günlükte "HATA: oyun modu 10 saniyedir … adımında" satırı çıkar. **DURDUR** ile durdurun (program donmaz), oyunu kenarlıksız pencereye alıp yeniden deneyin; sürerse tanı raporunu (Sistem → Tanı raporu oluştur) paylaşın. |
| OBS / Game Bar üretilen kareleri kaydetmiyor | Yakalama: WGC kullanın (DXGI'de overlay ekran yakalamadan hariç tutulur). |
| HDR'de renkler soluk / aşırı parlak | `--hdr on` / `--hdr off` ile zorlayın; varsayılan monitörün Windows HDR ayarını izler. |
| Monitör değiştirdim / sürücü güncellendi | GarlyFG kendini yeniden kurar ("kurtarma" sayacı artar). Durmazsa oyun modunu kapatıp açın. |
| Sayaç oyunun HUD'unu kapatıyor | Ayarlar → FPS sayacı → Konum / Kenar boşluğu / Boyut ile taşıyın veya Ctrl+Alt+H ile gizleyin. |

Sorun bildirirken tanı raporunu (Sistem → **Tanı raporu oluştur** ya da `garlyfg-cli.exe --diag`) (sürüm, GPU, HAGS / HDR / VRR, ayarlar, profiller, son günlük
satırları, oturum özetleri, çökme dökümleri) ekleyin. Dosyalar:

- Ayarlar ve profiller: `%APPDATA%\GarlyFG\`
- Günlük, oturum özetleri, çökme dökümleri: `%LOCALAPPDATA%\GarlyFG\`

## 9. Sık sorulan sorular

**Gecikme ekler mi?** Ara kare için bir sonraki gerçek karenin gelmesi beklendiğinden "Düşük" modda yaklaşık bir oyun
karesi kadar gecikme ekler. "Ultra (tahmin)" gerçek kareyi hemen gösterir ve ara kareleri ileriye tahmin eder; harici
ölçümde 60 FPS'te Düşük'ten 8–15 ms daha düşük gecikme verdi.

**Hangi oyunlarda çalışır?** Pencereli veya kenarlıksız çalışan her oyunda; oyunla bütünleşme gerekmez. HUD ve
altyazılar korunur, ancak yarı saydam HUD panellerinde hafif kayma görülebilir.

**Kendi FPS sayacım neden artışı göstermiyor?** Oyun içi FPS sayaçları yalnız oyunun kendi karelerini görür.
GarlyFG'nin sayacı (overlay) ekrana giden gerçek çıkışı gösterir.

**İki ekran kartım var.** "FG GPU'su" ile Frame Gen'i diğer karta verebilirsiniz; kareler kartlar arasında kopyalanır.

**Çok hızlı sahnelerde neden bozulma oluyor?** Kare başına 100 pikselden hızlı hareketlerde ve açığa çıkan arka
planda tahmin zorlaşır. "Hızlı hareket fallback" bu bölgelerde gerçek kareye yaklaşır.

## 10. Test oyunu

`tools\fg_testwindow.exe` GarlyFG'yi gerçek oyun olmadan denemek için küçük bir 3B oyundur. Bir avluda birinci şahıs
kamerayla yürür, koşar, fareyle hızla döner, nişan alır, zıplar. Sahne GPU'da çizilir ve GPU'yu bir oyun gibi doldurur.
Oyunlarda Frame Gen'i zorlayan her şey içindedir: HUD, altyazılar, duman, patlamalar, su birikintisi yansımaları, gece
ve el feneri, film greni, hareket bulanıklığı, takılmalar.

En kolay yol: GarlyFG'nin Oyun Modu sayfasında **Test oyunu**. Test oyunu 40 FPS'te açılır ve oyun modu ona bağlanır.
Komut satırından:

```powershell
tools\fg_testwindow.exe --preset explore                 # 40 FPS, değişken FPS, film görünümü
tools\fg_testwindow.exe --preset night                   # 30 FPS gece + el feneri (The Last of Us benzeri)
tools\fg_testwindow.exe --preset stress --fullscreen     # takılmalar, hareket bulanıklığı, ağır GPU
garlyfg-cli.exe --capture "GarlyFG Test" -m 2
```

Hazır ayarlar: `clean` (yalnız sahne), `shooter` (60 FPS), `explore`, `night`, `stress`. Ayrıca verilen seçenekler
hazır ayarı geçersiz kılar.

Test oyununda kullanılan tuşlar (F1 hepsini sağ üstteki panelde gösterir):

| Tuş | Ne yapar |
|---|---|
| F1 | Bilgi paneli: FPS, kare süresi grafiği, GPU süresi, bölüm, ayarlar |
| 1-8 | FPS sınırı: 30 / 40 / 45 / 60 / 90 / 120 / 144 / sınırsız |
| G | GPU yükü: %0 / %50 / %90 (çizim dahil, kare süresinin payı) |
| T | Kare zamanlaması: sabit, titreşimli, takılmalı, değişken FPS, kare düşmeli |
| [ ] / L | Önceki / sonraki rota bölümü; L bulunduğu bölümü döngüye alır |
| C | Serbest kamera (WASD, Shift koş, fare bak) / senaryo |
| H | HUD: oyun HUD'u, sade (nişangâh + altyazı), klasik, kapalı |
| E | Efektler (ateş, duman, kıvılcım, patlama, yansımalar) |
| N / F | Gece / el feneri |
| B | Son işlem: kapalı, film (gren, vinyet, renk sapması), film + hareket bulanıklığı |
| V | V-Sync |
| P | Duraklat (aynı kare tekrar sunulur) |
| F11, Alt+Enter | Kenarlıksız tam ekran |
| F12 | Ekran görüntüsü (BMP, çalışma klasörüne) |

Rota 62 saniyedir ve bölümlere ayrılır: hızlı 90° ve 125° dönüşler, sağ-sol dönüşler, revak, koşu, düz koşu, nişan alma
(zoom), zıplama, çömelme, 360° tarama, sandık çevresinde daire, çit boyunca koşu. Zor bir bölümü tekrar tekrar
izlemek için `--segment flick125` (liste: `--list-segments`) ya da oyunda **L**.

Ölçüm için `--record KLASÖR` sahneyi 120 Hz sabit adımla kaydeder. `fg_quality --corpus KLASÖR --stride 2` ara kareleri
gerçek ara anlarla karşılaştırır (2 adım = 60 FPS oyun, 4 adım = 30 FPS).
