# GarlyFG — Ölçümler

> README'den taşındı (Oturum 6). Güncel kalite / canlı sayılar: `fg_quality`, `fg_bench --stages`, `fg_livecheck`.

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
- **4x / 60 FPS** (hedef 240) ekranın 200 Hz yenilemesini aşar; DWM fazla kareleri atar (çarpan kullanıcının seçimi, uyarı verilmez).
- **NVIDIA arka plan sınırının etkisi** (aynı test, 2x / 30 FPS):

  | "Arka Plan Uygulaması Maks. Kare Hızı" | Present | Çıkış | Atlanan kare |
  |---|---|---|---|
  | Açık (30) | 31–33 ms | 30 FPS (hedef 60) | ~her ikinci kare |
  | Kapalı | 0.17 ms | 60 FPS | 0 |

