# GarlyFG Kullanıcı Kılavuzu

GarlyFG, oyunun iki gerçek karesi arasındaki hareketi tahmin edip aralarına yapay kareler üretir ve bunları oyunun
üstündeki şeffaf bir pencerede (overlay) gösterir. Oyuna kod enjekte etmez; oyun penceresini Windows'un ekran yakalama
arayüzüyle okur. DirectX 11 destekleyen her ekran kartında (NVIDIA, AMD, Intel) çalışır.

## 1. Gereksinimler

- Windows 10 1903 veya daha yeni, ya da Windows 11 (64 bit).
- DirectX 11 (Feature Level 11_0) destekli ekran kartı.
- Oyun **pencereli** veya **kenarlıksız tam ekran** çalışmalı; özel (exclusive) tam ekran yakalanamaz.
- Terminal penceresi en az 90 x 28 karakter (Windows Terminal önerilir).

## 2. Kurulum

1. `GarlyFG-<sürüm>-win64.zip` dosyasını bir klasöre açın.
2. `garlyfg.exe`'yi çalıştırın. Kurulum veya yönetici yetkisi gerekmez.
3. İlk açılışta **kurulum önerileri** penceresi gelir (ekran kartı, HAGS, VRR, önerilen FPS sınırları). Herhangi bir
   tuşla kapanır, `Y` ile yeniden açılır.

`tools\` klasöründeki `fg_*.exe` araçları test ve ölçüm içindir; normal kullanımda gerekmez.

## 3. Hızlı başlangıç

1. `garlyfg.exe` açıkken oyunu başlatın (pencereli / kenarlıksız).
2. Oyundayken **Ctrl+Alt+G**'ye basın: Frame Gen o anda öndeki pencereye uygulanır. Tekrar basınca kapanır.
3. Alternatif: GarlyFG penceresinde **Enter** → listeden oyun penceresini seçin → **Enter**.
4. Overlay'in sol üstünde `2x 60>120 FPS` gibi bir sayaç görünür: çarpan, oyunun gerçek FPS'i ve ekrana giden FPS.

Öneri: oyunda bir FPS sınırı koyun ve V-Sync'i kapatın. 144 Hz ekranda 2x için 72, 3x için 48, 4x için 36 FPS gibi
(ekran tazelemesi / çarpan). "Ekrana uyarla" çarpanında sınır şart değildir ama sabit FPS daha akıcıdır.

## 4. Ayarlar

`↑↓` ile seçin, `←→` ile değiştirin. Seçili ayarın açıklaması ayarlar panelinin altında görünür. `A` gelişmiş
ayarları açar / kapatır. Ayarlar `%APPDATA%\GarlyFG\ayarlar.ini` dosyasına kendiliğinden kaydedilir.

| Ayar | Seçenekler | Ne işe yarar |
|---|---|---|
| Çarpan | 2x, 3x, 4x, Ekrana uyarla | Gerçek kare başına gösterilen kare. "Ekrana uyarla" çıkışı monitör tazelemesine sabitler (ör. 47 FPS → 200 Hz = 4.26x). Ekran kartı oyunla doluyken (sunum yavaş, çok sayıda düzensiz kare) tazelemenin yarısına iner, rahatlayınca geri döner: The Last of Us'ta 200 → 100 FPS, oyun +%8, sayaçta çok daha az kırmızı. |
| Kalite | Performans, Dengeli, Kalite | Hareket tahmininin ayrıntısı. Performans en ucuz; tümleşik GPU'larda önerilir. |
| Akış ölçeği | Otomatik, %100, %50, %25, %12.5 | Hareket çözünürlüğü. Otomatik: GarlyFG'nin GPU işi oyunun kare süresinin %80'ini geçerse düşürür. |
| Gecikme | Otomatik, Düşük, Dengeli, Pürüzsüz, Ultra (tahmin) | Otomatik (varsayılan) / Düşük / Dengeli / Pürüzsüz: ara kare, iki gerçek karenin arası; görüntü temiz, gecikme oyunun kare süresiyle büyür (The Last of Us 35–40 FPS: 2x 15–20 ms, 3x 22–30 ms). Pürüzsüz eşit aralık için biraz daha bekletir. Ultra: gerçek kare hemen gösterilir, sonraki kareler ileriye tahmin edilir (ekrana 2–9 ms); hızlı harekette ve tekrarlayan desenlerde (pencere ızgarası, çit) kenarlarda iz / yırtılma bırakabilir. |
| FPS sayacı | Açık, Kapalı | Overlay'deki sayaç ve kare süresi grafiği. Oyunda Ctrl+Alt+H ile de aç / kapa. |
| Kesme algıla | Açık, Kapalı | Sahne değişiminde iki ilgisiz kare karıştırılmaz. |
| FG GPU'su | Otomatik, kart listesi | Frame Gen'in çalışacağı ekran kartı. |
| *Gelişmiş:* Güç tasarrufu | Kapalı, Açık | Dizüstü / pil: tümleşik GPU'da Performans, daha erken akış düşürme, en çok 120 FPS çıkış. |
| *Gelişmiş:* Sayaç konumu | Sol üst, Sağ üst, Sol alt, Sağ alt | Overlay sayacının köşesi. |
| *Gelişmiş:* Hedef FPS | Ekran Hz, 60, 90, 100, 120, 144, 165, 240 | Çarpan "Ekrana uyarla" iken çıkış hedefi. Ekran Hz en akıcısı. Daha düşük hedef GPU yükünü azaltır ama titremeyi artırır: overlay Windows'un sabit tazelemesiyle birleştirilir, VRR'den yararlanmaz. |
| *Gelişmiş:* Yakalama | Otomatik (WGC), WGC, DXGI (deneysel) | DXGI'de overlay kayıt yazılımlarında görünmez (OBS üretilen kareleri kaydedemez). |
| *Gelişmiş:* HUD koruma | Açık, Kapalı | Sabit HUD ve altyazılar yerinde kalır. |
| *Gelişmiş:* Hızlı hareket fallback | Kapalı, Normal, Yüksek | Hareket güvenilmezse en yakın gerçek kareye yaklaşır (hayalet yerine takılma). |
| *Gelişmiş:* Nöral iyileştirme | Kapalı, Açık (deneysel) | Küçük bir sinir ağı düzeltmesi; her sahnede kazandırmadığı için kapalı. |

Demo ve test ayarları (Sahne, Temel FPS, Çözünürlük, Ağır çekim, Backend) yalnız gelişmiş modda görünür ve oyun
modunu etkilemez.

## 5. Kısayollar

| Nerede | Tuş | İşlev |
|---|---|---|
| Oyunda | Ctrl+Alt+G | Frame Gen aç / kapat (öndeki pencere) |
| Oyunda | Ctrl+Alt+M | Çarpanı değiştir (2x → 3x → 4x) |
| Oyunda | Ctrl+Alt+H | Overlay sayacını göster / gizle |
| GarlyFG | Enter | Oyun modu: pencere seç |
| GarlyFG | O | Oyun modunu durdur |
| GarlyFG | T | (oyun modunda) bu oyun için otomatik başlatma |
| GarlyFG | L | Oyun profilleri |
| GarlyFG | Y | Kurulum önerileri |
| GarlyFG | A | Gelişmiş ayarlar |
| GarlyFG | Q | Çıkış |

## 6. Oyun profilleri ve otomatik başlatma

Oyun modu bir oyunda başlayınca o oyunun ayarları ayrı bir profile kaydedilir
(`%APPDATA%\GarlyFG\profiller\<oyun>.exe.ini`) ve bir dahaki sefere kendiliğinden yüklenir. Oyun modundayken `T`,
o oyun öne geldiğinde Frame Gen'i kendiliğinden başlatır.

`L` profil ekranını açar: `Enter` profilin ayarlarını yükler, `W` geçerli ayarları seçili profile yazar, `T` otomatik
başlatmayı açar / kapar, `X` (iki kez) profili siler, `Esc` kapatır.

## 7. Komut satırı

```powershell
garlyfg.exe --list-windows                               # yakalanabilir pencereler
garlyfg.exe --capture "Oyun Adı" -m 3                    # arayüzsüz oyun modu, 3x
garlyfg.exe --capture "Oyun Adı" --target refresh        # ekrana uyarla
garlyfg.exe --capture "Oyun Adı" --latency ultra         # en düşük gecikme
garlyfg.exe --capture "Oyun Adı" --counter-pos br --counter-detail on
garlyfg.exe --diag                                       # tanı raporu
garlyfg.exe --help                                       # tüm seçenekler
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
| Oyun modu bir adımda 10 sn'den uzun kalıyor | Günlükte "HATA: oyun modu 10 saniyedir … adımında" satırı çıkar. `O` ile durdurun (program donmaz), oyunu kenarlıksız pencereye alıp yeniden deneyin; sürerse `garlyfg --diag` raporunu paylaşın. |
| OBS / Game Bar üretilen kareleri kaydetmiyor | Yakalama: WGC kullanın (DXGI'de overlay ekran yakalamadan hariç tutulur). |
| HDR'de renkler soluk / aşırı parlak | `--hdr on` / `--hdr off` ile zorlayın; varsayılan monitörün Windows HDR ayarını izler. |
| Monitör değiştirdim / sürücü güncellendi | GarlyFG kendini yeniden kurar ("kurtarma" sayacı artar). Durmazsa oyun modunu kapatıp açın. |
| Sayaç oyunun HUD'unu kapatıyor | Gelişmiş → Sayaç konumu ile başka köşeye alın veya Ctrl+Alt+H ile gizleyin. |

Sorun bildirirken `garlyfg.exe --diag` çıktısını (sürüm, GPU, HAGS / HDR / VRR, ayarlar, profiller, son günlük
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

En kolay yol: GarlyFG'de **Enter** → pencere listesinde **T**. Test oyunu 40 FPS'te açılır ve oyun modu ona bağlanır.
Komut satırından:

```powershell
tools\fg_testwindow.exe --preset explore                 # 40 FPS, değişken FPS, film görünümü
tools\fg_testwindow.exe --preset night                   # 30 FPS gece + el feneri (The Last of Us benzeri)
tools\fg_testwindow.exe --preset stress --fullscreen     # takılmalar, hareket bulanıklığı, ağır GPU
garlyfg.exe --capture "GarlyFG Test" -m 2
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
