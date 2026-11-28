# Değişiklik günlüğü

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
