// fg_quality - frame generation quality regression test against analytic ground truth.
//
//   fg_quality [--backend all|cpu|d3d11] [--adapter N|warp] [--scene all|objects,pan,rotate,fast,scenecut]
//              [--multiplier 2,3,4] [--res WxH] [--pairs N] [--quality balanced] [--ci] [--dump DIR]
//   fg_quality --compare [--adapter N|warp] [--res WxH]      CPU vs D3D11 output consistency

#include <cstdio>

#include "tool_common.hpp"

using namespace gfg;

namespace {

int runCompare(const tools::Args& args) {
#if !defined(GARLYFG_HAS_D3D11)
    (void)args;
    std::printf("D3D11 backend bu derlemede yok, karşılaştırma atlandı.\n");
    return 0;
#else
    const auto res = tools::parseResList(args.get("res"), {{960, 540}}).front();
    FGSettings s;
    QualityPreset q;
    if (parseQuality(args.get("quality", "balanced"), q)) s.quality = q;
    s.adapterIndex = tools::parseAdapter(args);
    std::string err;
    s.backend = BackendType::CPU;
    auto cpu = createAndInitialize(s, res.w, res.h, &err);
    s.backend = BackendType::D3D11;
    auto gpu = createAndInitialize(s, res.w, res.h, &err);
    if (!cpu || !gpu) {
        std::fprintf(stderr, "başlatma hatası: %s\n", err.c_str());
        return 1;
    }
    std::printf("CPU  : %s\nGPU  : %s | %s\n\n", cpu->name().c_str(), gpu->name().c_str(), gpu->deviceName().c_str());
    ThreadPool pool;
    tools::Table table({"Sahne", "t", "CPU-GPU PSNR", "CPU-GPU SSIM", "Durum"});
    bool ok = true;
    for (SceneType sc : {SceneType::Objects, SceneType::Pan, SceneType::Rotate, SceneType::Fast}) {
        SyntheticScene scene(sc, res.w, res.h, 5);
        ImageRGBA8 a, b, oc, og;
        scene.render(0, a, &pool);
        scene.render(1, b, &pool);
        cpu->setFrames(a, b);
        gpu->setFrames(a, b);
        for (float t : {0.25f, 0.5f, 0.75f}) {
            cpu->interpolate(t, &oc);
            gpu->interpolate(t, &og);
            const double p = psnr(oc, og), si = ssim(oc, og);
            // Both run the same algorithm; small differences come from float order / sampler precision.
            const bool pass = p >= 30.0;
            ok = ok && pass;
            table.add({toString(sc), tools::f2(t), tools::f2(p) + " dB", tools::f2(si, "%.4f"), pass ? "OK" : "FARKLI"});
        }
    }
    table.print();
    std::printf("\n%s\n", ok ? "SONUÇ: CPU ve GPU çıktısı tutarlı." : "SONUÇ: CPU ve GPU çıktısı ayrışıyor!");
    return ok ? 0 : 1;
#endif
}

// Evaluates a recorded corpus (fg_record) against its own in-between frames.
int runCorpus(const tools::Args& args) {
    const std::string dir = args.get("corpus");
    const int stride = std::max(2, args.getInt("stride", 2));
    Corpus corpus;
    std::string err;
    if (!loadCorpus(dir, corpus, &err, args.getInt("max-frames", 0))) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    const int w = corpus.frames.front().width, h = corpus.frames.front().height;
    std::printf("Korpus: %s | %zu kare | %dx%d | adım %d (= %dx Frame Gen değerlendirmesi)\n\n", dir.c_str(),
                corpus.frames.size(), w, h, stride, stride);
    tools::Table table({"Backend", "Örnek", "Atlanan", "GarlyFG PSNR", "SSIM", "Kenar", "Titreme", "Karışım PSNR",
                        "Kenar", "Titreme", "Kopya PSNR", "Kazanç"});
    int failures = 0;
    for (BackendType b : tools::parseBackends(args.get("backend", "all"))) {
        FGSettings s;
        s.backend = b;
        QualityPreset q;
        if (parseQuality(args.get("quality", "balanced"), q)) s.quality = q;
        s.adapterIndex = tools::parseAdapter(args);
        auto fg = createAndInitialize(s, w, h, &err);
        if (!fg) {
            std::fprintf(stderr, "[%s] başlatılamadı: %s\n", toString(b), err.c_str());
            ++failures;
            continue;
        }
        const CorpusResult r = evaluateCorpus(*fg, corpus, stride);
        table.add({fg->name(), std::to_string(r.samples), std::to_string(r.skipped), tools::f2(r.psnrFG) + " dB",
                   tools::f2(r.ssimFG, "%.4f"), tools::f2(r.edgeFG) + " dB", tools::f2(r.flickerFG),
                   tools::f2(r.psnrBlend) + " dB", tools::f2(r.edgeBlend) + " dB", tools::f2(r.flickerBlend),
                   tools::f2(r.psnrDup) + " dB", tools::f2(r.psnrFG - std::max(r.psnrBlend, r.psnrDup), "%+.2f dB")});
        if (r.samples == 0) ++failures;
    }
    table.print();
    std::printf("\nKenar = gradyan ağırlıklı PSNR (hale/kenar hatası). Titreme = ardışık ara karelerdeki hata değişimi (düşük iyi).\n");
    return failures ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    tools::Args args(argc, argv);
    if (args.has("help") || args.has("h")) {
        std::printf("fg_quality --corpus KLASÖR [--stride 2] [--backend ...] [--quality Q]   (fg_record kaydı)\n"
                    "fg_quality [--backend all|cpu|d3d11] [--adapter N|warp] [--scene all|objects,...]\n"
                    "           [--multiplier 2,3,4] [--res WxH] [--pairs N] [--quality Q] [--ci] [--dump DIR]\n"
                    "fg_quality --compare [--adapter N|warp] [--res WxH]\n");
        return 0;
    }
    if (args.has("compare")) return runCompare(args);
    if (args.has("corpus")) return runCorpus(args);

    const auto backends = tools::parseBackends(args.get("backend", "all"));
    std::vector<SceneType> scenes;
    const std::string sceneArg = args.get("scene", "all");
    if (sceneArg == "all") {
        for (int i = 0; i < static_cast<int>(SceneType::Count); ++i) scenes.push_back(static_cast<SceneType>(i));
    } else {
        for (auto& p : tools::split(sceneArg)) {
            SceneType sc;
            if (parseScene(p, sc)) scenes.push_back(sc);
        }
    }
    const auto mults = tools::parseIntList(args.get("multiplier"), {2, 3, 4});
    const auto res = tools::parseResList(args.get("res"), {{960, 540}}).front();
    const int pairs = args.getInt("pairs", 5);
    const bool ci = args.has("ci");
    FGSettings base;
    QualityPreset q;
    if (parseQuality(args.get("quality", "balanced"), q)) base.quality = q;
    // Scenes are anti-aliased (2x2) by default since Phase 9b; --aliased reproduces the older numbers.
    if (args.has("aliased")) SyntheticScene::setDefaultAntiAlias(1);
    else if (args.has("aa")) SyntheticScene::setDefaultAntiAlias(args.getInt("aa", 2));
    if (args.has("hud-protect")) base.hudProtection = args.get("hud-protect") != "off";
    if (args.has("neural")) base.neuralRefine = true;
    if (args.has("fallback")) base.fallbackStrength = static_cast<float>(args.getDouble("fallback", 0.0));
    if (args.has("hud")) {
        // One user static region in percent: x,y,w,h
        float x = 0, y = 0, w = 0, h = 0;
        if (std::sscanf(args.get("hud").c_str(), "%f,%f,%f,%f", &x, &y, &w, &h) == 4) {
            base.hudRects[0] = {x / 100.0f, y / 100.0f, (x + w) / 100.0f, (y + h) / 100.0f};
            base.hudRectCount = 1;
        }
    }
    base.adapterIndex = tools::parseAdapter(args);

#if defined(GARLYFG_HAS_D3D11)
    if (args.has("hdr")) {
        // HDR (scRGB FP16) path of the D3D11 backend, PSNR in PQ.
        std::printf("GarlyFG HDR kalite testi | %dx%d | %d kare çifti | scRGB, parlak noktalar 640 nit | PSNR PQ alanında\n\n",
                    res.w, res.h, pairs);
        tools::Table ht({"Sahne", "Çarpan", "GarlyFG PSNR (PQ)", "Karışım PSNR (PQ)", "Kazanç", "Tepe nit", "Kesme", "Durum"});
        int hf = 0;
        FGSettings hs = base;
        hs.adapterIndex = tools::parseAdapter(args);
        for (SceneType sc : scenes) {
            for (int m : mults) {
                HdrQualityResult r;
                std::string err;
                if (!evaluateHdrQuality(sc, res.w, res.h, m, pairs, hs, r, &err)) {
                    std::fprintf(stderr, "HDR testi başlatılamadı: %s\n", err.c_str());
                    return 1;
                }
                const bool pass = sc == SceneType::SceneCut ? r.sceneCuts == r.pairs * (m - 1) || r.sceneCuts >= r.pairs
                                                            : (r.sceneCuts == 0 && r.psnrFG >= r.psnrBlend + 1.0);
                hf += pass ? 0 : 1;
                ht.add({toString(sc), std::to_string(m) + "x", tools::f2(r.psnrFG) + " dB", tools::f2(r.psnrBlend) + " dB",
                        tools::f2(r.psnrFG - r.psnrBlend, "%+.2f dB"), tools::f2(r.peakNits, "%.0f"),
                        std::to_string(r.sceneCuts) + "/" + std::to_string(r.samples), pass ? "OK" : "BAŞARISIZ"});
            }
        }
        ht.print();
        std::printf(hf ? "SONUÇ: %d HDR testi başarısız.\n" : "SONUÇ: tüm HDR testleri geçti.\n", hf);
        return (args.has("ci") && hf) ? 1 : 0;
    }
#endif
    std::printf("GarlyFG kalite testi | %dx%d | %d kare çifti | kalite %s\n\n", res.w, res.h, pairs, toString(base.quality));
    tools::Table table({"Backend", "Sahne", "Çarpan", "GarlyFG PSNR", "SSIM", "Kenar", "Titreme", "HUD",
                        "Karışım PSNR", "Kenar", "Titreme", "HUD", "Kopya PSNR", "Kazanç", "Kesme", "Durum"});
    ThreadPool pool;
    int failures = 0;
    for (BackendType b : backends) {
        FGSettings s = base;
        s.backend = b;
        std::string err;
        auto fg = createAndInitialize(s, res.w, res.h, &err);
        if (!fg) {
            std::fprintf(stderr, "[%s] başlatılamadı: %s\n", toString(b), err.c_str());
            ++failures;
            continue;
        }
        std::printf("[%s] %s\n", fg->name().c_str(), fg->deviceName().c_str());
        for (SceneType sc : scenes) {
            for (int m : mults) {
                const QualityResult r = evaluateQuality(*fg, sc, m, pairs, &pool, 7, args.has("verbose"), args.has("extrapolate"));
                const double gain = r.psnrFG - std::max(r.psnrBlend, r.psnrDup);
                bool pass;
                if (sc == SceneType::SceneCut) {
                    // A cut must be detected every time and the output must be the nearest
                    // real frame (no ghosted cross-fade of two unrelated images).
                    pass = r.sceneCutsDetected == r.pairs && r.psnrFG >= r.psnrDup - 0.05 &&
                           (args.has("extrapolate") || r.psnrFG > r.psnrBlend);  // extrapolation: blend == newest frame
                } else {
                    // Extrapolation: must beat holding the newest frame (blend == dup there).
                    pass = r.sceneCutsDetected == 0 && r.psnrFG >= r.psnrBlend + 1.0 && r.psnrFG >= r.psnrDup + 1.0 &&
                           r.ssimFG >= r.ssimBlend;
                }
                failures += pass ? 0 : 1;
                table.add({fg->name(), toString(sc), std::to_string(m) + "x", tools::f2(r.psnrFG) + " dB",
                           tools::f2(r.ssimFG, "%.4f"), tools::f2(r.edgeFG) + " dB", tools::f2(r.flickerFG),
                           tools::f2(r.hudFG) + " dB", tools::f2(r.psnrBlend) + " dB", tools::f2(r.edgeBlend) + " dB",
                           tools::f2(r.flickerBlend), tools::f2(r.hudBlend) + " dB",
                           tools::f2(r.psnrDup) + " dB", tools::f2(gain, "%+.2f dB"),
                           std::to_string(r.sceneCutsDetected) + "/" + std::to_string(r.pairs), pass ? "OK" : "BAŞARISIZ"});
            }
        }
        if (args.has("dump")) {
            // Visual inspection: first pair of every scene at t = 0.5.
            const std::string dir = args.get("dump", ".");
            for (SceneType sc : scenes) {
                SyntheticScene scene(sc, res.w, res.h, 7);
                ImageRGBA8 a, bb, gt, out, blend;
                scene.render(0, a, &pool);
                scene.render(1, bb, &pool);
                scene.render(0.5, gt, &pool);
                fg->setFrames(a, bb);
                fg->interpolate(0.5f, &out);
                blendImages(a, bb, 0.5f, blend);
                const std::string p = dir + "/" + toString(fg->type()) + "_" + toString(sc);
                saveBMP(p + "_0_a.bmp", a);
                saveBMP(p + "_1_b.bmp", bb);
                saveBMP(p + "_2_gt.bmp", gt);
                saveBMP(p + "_3_garlyfg.bmp", out);
                saveBMP(p + "_4_blend.bmp", blend);
                FlowDebug fd;
                if (fg->readFlow(fd)) saveBMP(p + "_5_flow.bmp", visualizeFlow(fd, res.w, res.h));
            }
            std::printf("  görüntüler yazıldı: %s\n", dir.c_str());
        }
    }
    std::printf("\n");
    table.print();
    std::printf("\nKazanç = GarlyFG PSNR - max(karışım, kopya). Kesme = algılanan sahne kesmesi / çift.\nHUD = sabit katmanlar (sol üst kutu + alt orta altyazı benzeri metin) içindeki PSNR.\n");
    if (failures) std::printf("SONUÇ: %d test başarısız.\n", failures);
    else std::printf("SONUÇ: tüm testler geçti.\n");
    return (ci && failures) ? 1 : 0;
}
