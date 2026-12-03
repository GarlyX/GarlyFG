// fg_quality - frame generation quality regression test against analytic ground truth.
//
//   fg_quality [--backend all|cpu|d3d11] [--adapter N|warp] [--scene all|objects,pan,rotate,fast,scenecut]
//              [--multiplier 2,3,4] [--res WxH] [--pairs N] [--quality balanced] [--ci] [--dump DIR]
//   fg_quality --compare [--adapter N|warp] [--res WxH]      CPU vs D3D11 output consistency
//   fg_quality --corpus DIR | --corpus-dir DIR [--stride 2,3,4]   recorded corpora (fg_record)

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <iostream>
#include <iterator>
#include <string>

#include "json_report.hpp"
#include "tool_common.hpp"

using namespace gfg;

namespace {

struct QualityJsonRecord {
    std::string backend;
    QualityResult result;
};

// Baselines intentionally contain CPU numbers only: GPU timings are machine dependent.
int checkBaseline(const std::string& path, int width, int height,
                  const std::vector<QualityJsonRecord>& records) {
    if (path.empty()) {
        std::fprintf(stderr, "HATA: --baseline için bir JSON dosyası belirtin.\n");
        return 1;
    }
    std::ifstream input(path);
    if (!input) {
        std::fprintf(stderr, "HATA: temel dosyası açılamadı: %s\n", path.c_str());
        return 1;
    }
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    double expectedWidth = 0, expectedHeight = 0;
    std::vector<std::string> objects;
    if (!tools::jsonNumberField(text, "width", expectedWidth) ||
        !tools::jsonNumberField(text, "height", expectedHeight) ||
        !tools::jsonArrayObjects(text, "results", objects) || objects.empty() ||
        expectedWidth != width || expectedHeight != height) {
        std::fprintf(stderr, "HATA: temel dosyası geçersiz veya çözünürlüğü %dx%d değil.\n", width, height);
        return 1;
    }
    int failures = 0, matches = 0;
    for (const auto& object : objects) {
        std::string backend, scene;
        double multiplier = 0, psnr = 0, edge = 0, hud = 0;
        if (!tools::jsonField(object, "backend", backend) || backend != "cpu" ||
            !tools::jsonField(object, "scene", scene) ||
            !tools::jsonNumberField(object, "multiplier", multiplier) ||
            !tools::jsonNumberField(object, "psnr", psnr) || !tools::jsonNumberField(object, "edge_psnr", edge) ||
            !tools::jsonNumberField(object, "hud_psnr", hud)) {
            std::fprintf(stderr, "HATA: temelde eksik, geçersiz veya CPU olmayan kayıt var.\n");
            ++failures;
            continue;
        }
        const auto found = std::find_if(records.begin(), records.end(), [&](const QualityJsonRecord& record) {
            return record.backend == backend && toString(record.result.scene) == scene &&
                   record.result.multiplier == static_cast<int>(multiplier);
        });
        if (found == records.end()) {
            std::fprintf(stderr, "TEMEL EKSİK: cpu %s %dx için güncel sonuç yok.\n", scene.c_str(),
                         static_cast<int>(multiplier));
            ++failures;
            continue;
        }
        ++matches;
        const QualityResult& r = found->result;
        const bool pass = r.psnrFG >= psnr - 0.2 && r.edgeFG >= edge - 0.2 && r.hudFG >= hud - 0.2;
        if (!pass) {
            std::fprintf(stderr, "TEMEL GERİLEMESİ: %s %dx | PSNR %.2f / %.2f, kenar %.2f / %.2f, HUD %.2f / %.2f dB\n",
                         scene.c_str(), static_cast<int>(multiplier), r.psnrFG, psnr, r.edgeFG, edge, r.hudFG, hud);
            ++failures;
        }
    }
    if (matches != static_cast<int>(records.size())) {
        std::fprintf(stderr, "HATA: temel kapsamı güncel çalışmayla aynı değil (%d / %zu kayıt).\n", matches, records.size());
        ++failures;
    }
    std::fprintf(stderr, "CPU kalite temeli: %s (%d kayıt, PSNR/kenar/HUD toleransı -0.2 dB).\n",
                 failures ? "BAŞARISIZ" : "geçti", matches);
    return failures;
}

void writeQualityJson(std::ostream& out, int width, int height, int pairs, const std::string& quality,
                      const std::vector<QualityJsonRecord>& records) {
    out << "{\n  \"schema\": 1,\n  \"suite\": \"quality\",\n"
        << "  \"config\": {\"backend\": \"cpu\", \"width\": " << width << ", \"height\": " << height
        << ", \"pairs\": " << pairs << ", \"seed\": 7, \"anti_alias\": 2, \"quality\": "
        << tools::jsonString(quality) << "},\n  \"tolerance_db\": 0.2,\n  \"results\": [\n";
    for (size_t i = 0; i < records.size(); ++i) {
        const auto& record = records[i];
        const QualityResult& r = record.result;
        out << "    {\"backend\": " << tools::jsonString(record.backend) << ", \"scene\": "
            << tools::jsonString(toString(r.scene)) << ", \"multiplier\": " << r.multiplier
            << ", \"samples\": " << r.samples << ", \"psnr\": " << tools::jsonNumber(r.psnrFG)
            << ", \"ssim\": " << tools::jsonNumber(r.ssimFG) << ", \"edge_psnr\": " << tools::jsonNumber(r.edgeFG)
            << ", \"flicker\": " << tools::jsonNumber(r.flickerFG) << ", \"hud_psnr\": " << tools::jsonNumber(r.hudFG)
            << ", \"blend_psnr\": " << tools::jsonNumber(r.psnrBlend) << ", \"copy_psnr\": "
            << tools::jsonNumber(r.psnrDup) << ", \"scene_cuts\": " << r.sceneCutsDetected << "}"
            << (i + 1 == records.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
}

}  // namespace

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

// The profiled two-dispatch interpolation path must be byte-identical to the production kernel.
int runCompareStages(const tools::Args& args) {
#if !defined(GARLYFG_HAS_D3D11)
    (void)args;
    std::printf("D3D11 backend bu derlemede yok, karşılaştırma atlandı.\n");
    return 0;
#else
    const auto res = tools::parseResList(args.get("res"), {{960, 540}}).front();
    FGSettings normal, profiled;
    QualityPreset q;
    if (parseQuality(args.get("quality", "balanced"), q)) normal.quality = q;
    normal.backend = BackendType::D3D11;
    normal.adapterIndex = tools::parseAdapter(args);
    profiled = normal;
    profiled.profileStages = true;
    std::string err;
    auto single = createAndInitialize(normal, res.w, res.h, &err);
    auto split = createAndInitialize(profiled, res.w, res.h, &err);
    if (!single || !split) {
        std::fprintf(stderr, "başlatma hatası: %s\n", err.c_str());
        return 1;
    }
    std::printf("Tek geçiş / profilli iki geçiş: %s | %dx%d\n\n", single->deviceName().c_str(), res.w, res.h);
    ThreadPool pool;
    tools::Table table({"Sahne", "t", "Farklı bayt", "En büyük kanal farkı", "Durum"});
    bool ok = true;
    for (SceneType sc : {SceneType::Objects, SceneType::Pan, SceneType::Rotate, SceneType::Fast, SceneType::SceneCut}) {
        SyntheticScene scene(sc, res.w, res.h, 5);
        ImageRGBA8 a, b, one, two;
        scene.render(0, a, &pool);
        scene.render(1, b, &pool);
        single->setFrames(a, b);
        split->setFrames(a, b);
        for (float t : {0.25f, 0.5f, 0.75f, 1.25f}) {
            if (!single->interpolate(t, &one) || !split->interpolate(t, &two)) return 1;
            size_t different = 0;
            int maximum = 0;
            for (size_t i = 0; i < one.pixels.size(); ++i) {
                const int d = std::abs(static_cast<int>(one.pixels[i]) - static_cast<int>(two.pixels[i]));
                different += d != 0 ? 1 : 0;
                maximum = std::max(maximum, d);
            }
            const bool pass = different == 0;
            ok = ok && pass;
            table.add({toString(sc), tools::f2(t), std::to_string(different), std::to_string(maximum),
                       pass ? "ÖZDEŞ" : "FARKLI"});
        }
    }
    table.print();
    std::printf("\nKurtarma araması tetik oranı (son çift): %.2f%%\n", 100.0 * split->stats().rescueFraction);
    std::printf("%s\n", ok ? "SONUÇ: profilli yol üretim çıktısıyla bayt bayt özdeş."
                            : "SONUÇ: profilli yol üretim çıktısını değiştirdi!");
    return ok ? 0 : 1;
#endif
}

// Evaluates recorded corpora (fg_record) against their own in-between frames. --corpus DIR evaluates one
// recording, --corpus-dir DIR every recording below DIR (sub folders with times.txt); --stride 2,3,4 measures
// several multipliers at once (stride s = every s-th frame is "real", the s-1 frames in between are ground truth).
std::vector<std::string> corpusDirs(const tools::Args& args) {
    std::vector<std::string> dirs;
    if (args.has("corpus")) dirs.push_back(args.get("corpus"));
    if (args.has("corpus-dir")) {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(args.get("corpus-dir"), ec))
            if (e.is_directory() && std::filesystem::exists(e.path() / "times.txt")) dirs.push_back(e.path().string());
        std::sort(dirs.begin(), dirs.end());
    }
    return dirs;
}

int runCorpus(const tools::Args& args) {
    const std::vector<std::string> dirs = corpusDirs(args);
    if (dirs.empty()) {
        std::fprintf(stderr, "HATA: değerlendirilecek korpus yok (--corpus KLASÖR veya times.txt içeren alt klasörlü --corpus-dir).\n");
        return 1;
    }
    std::vector<int> strides;
    for (int st : tools::parseIntList(args.get("stride"), {2}))
        if (std::find(strides.begin(), strides.end(), std::max(2, st)) == strides.end()) strides.push_back(std::max(2, st));
    const auto backends = tools::parseBackends(args.get("backend", "all"));
    tools::Table table({"Korpus", "Boyut", "Adım", "Backend", "Örnek", "Atlanan", "GarlyFG PSNR", "SSIM", "Kenar",
                        "Titreme", "Karışım PSNR", "Kenar", "Titreme", "Kopya PSNR", "Kazanç"});
    struct Sum { double gain = 0, psnr = 0; int n = 0; };
    std::map<int, Sum> perStride;  // mean over all corpora and backends, per stride
    std::vector<std::string> borderLines;
    int failures = 0;
    for (const std::string& dir : dirs) {
        Corpus corpus;
        std::string err;
        if (!loadCorpus(dir, corpus, &err, args.getInt("max-frames", 0))) {
            std::fprintf(stderr, "HATA: %s: %s\n", dir.c_str(), err.c_str());
            ++failures;
            continue;
        }
        const int w = corpus.frames.front().width, h = corpus.frames.front().height;
        const std::string name = std::filesystem::path(dir).filename().string();
        std::printf("Korpus: %s | %zu kare | %dx%d\n", dir.c_str(), corpus.frames.size(), w, h);
        for (BackendType b : backends) {
            FGSettings s;
            s.backend = b;
            QualityPreset q;
            if (parseQuality(args.get("quality", "balanced"), q)) s.quality = q;
            s.adapterIndex = tools::parseAdapter(args);
            if (args.has("fallback")) s.fallbackStrength = static_cast<float>(args.getDouble("fallback", 0.0));
            if (args.has("flow")) s.flowLevel = args.getInt("flow", 0);
            // Parameter sweeps on real recordings: --set occlusion_tau=1.5,scene_cost_threshold=0.05
            for (const std::string& kv : tools::split(args.get("set"))) {
                const size_t eq = kv.find('=');
                if (eq == std::string::npos) continue;
                const std::string k = kv.substr(0, eq);
                const float v = static_cast<float>(std::atof(kv.c_str() + eq + 1));
                if (k == "occlusion_tau") s.occlusionTau = v;
                else if (k == "scene_cost_threshold") s.sceneCostThreshold = v;
                else if (k == "scene_fraction_threshold") s.sceneFractionThreshold = v;
                else if (k == "scene_hard_cost_threshold") s.sceneHardCostThreshold = v;
                else if (k == "scene_hard_fraction_threshold") s.sceneHardFractionThreshold = v;
                else if (k == "fallback") s.fallbackStrength = v;
                else if (k == "fallback_cost0") s.fallbackCost0 = v;
                else if (k == "fallback_cost1") s.fallbackCost1 = v;
                else std::fprintf(stderr, "UYARI: --set bilinmeyen anahtar %s\n", k.c_str());
            }
            auto fg = createAndInitialize(s, w, h, &err);
            if (!fg) {
                std::fprintf(stderr, "[%s] başlatılamadı: %s\n", toString(b), err.c_str());
                ++failures;
                continue;
            }
            for (int stride : strides) {
                CorpusResult r;
                if (args.has("hdr")) {
                    // SDR game through HDR capture: PQ PSNR of the FP16 path against the same frames in scRGB.
                    std::string herr;
                    FGSettings hs = s;
                    if (!evaluateHdrCorpus(corpus, stride, args.has("extrapolate"),
                                           static_cast<float>(args.getDouble("sdr-white", 200.0)), hs, r, &herr))
                        std::fprintf(stderr, "HDR: %s\n", herr.c_str());
                    std::printf("HDR %s %dx: GarlyFG %.2f dB (PQ), kopya %.2f dB, kazanç %+.2f dB\n", name.c_str(), stride,
                                r.psnrFG, r.psnrDup, r.psnrFG - r.psnrDup);
                    continue;
                }
                r = evaluateCorpus(*fg, corpus, stride, args.has("extrapolate"), args.get("dump"), args.has("verbose"));
                const double gain = r.psnrFG - std::max(r.psnrBlend, r.psnrDup);
                table.add({name, std::to_string(w) + "x" + std::to_string(h), std::to_string(stride) + "x", fg->name(),
                           std::to_string(r.samples), std::to_string(r.skipped), tools::f2(r.psnrFG) + " dB",
                           tools::f2(r.ssimFG, "%.4f"), tools::f2(r.edgeFG) + " dB", tools::f2(r.flickerFG),
                           tools::f2(r.psnrBlend) + " dB", tools::f2(r.edgeBlend) + " dB", tools::f2(r.flickerBlend),
                           tools::f2(r.psnrDup) + " dB", tools::f2(gain, "%+.2f dB")});
                if (r.samples == 0) {
                    ++failures;
                    continue;
                }
                borderLines.push_back(name + " " + std::to_string(stride) + "x " + fg->name() + ": GarlyFG " +
                                      tools::f2(r.borderFG) + " dB, karışım " + tools::f2(r.borderBlend) + " dB | bloklanma (en kötü %5 blok payı) %" +
                                      tools::f2(100.0 * r.blockShareFG, "%.0f") + " | kopyadan kötü kare " +
                                      std::to_string(r.worseThanCopy) + "/" + std::to_string(r.samples));
                Sum& sum = perStride[stride];
                sum.gain += gain;
                sum.psnr += r.psnrFG;
                ++sum.n;
            }
        }
    }
    std::printf("\n");
    table.print();
    // Outer 32 px of the frame: smearing where content enters the screen on camera motion.
    std::printf("\nKenar şeridi (dış 32 px) PSNR, bloklanma, kopyadan kötü kareler:\n");
    for (const auto& l : borderLines) std::printf("  %s\n", l.c_str());
    if (dirs.size() > 1 || backends.size() > 1)
        for (const auto& [stride, sum] : perStride)
            std::printf("Ortalama %dx (%d ölçüm): GarlyFG %.2f dB, en iyi basit yönteme göre %+.2f dB\n", stride, sum.n,
                        sum.psnr / sum.n, sum.gain / sum.n);
    std::printf("\nAdım s = kaydın her s. karesi gerçek kare, aradakiler doğruluk (s x Frame Gen). Kenar = gradyan ağırlıklı\n"
                "PSNR (hale/kenar hatası). Titreme = ardışık ara karelerdeki hata değişimi (düşük iyi). Atlanan = kayıt\n"
                "zamanlaması düzensiz olan gruplar.\n");
    return failures ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    tools::Args args(argc, argv);
    if (args.has("help") || args.has("h")) {
        std::printf("fg_quality --corpus KLASÖR | --corpus-dir ÜST_KLASÖR [--stride 2,3,4] [--backend ...] [--quality Q]\n"
                    "           (fg_record kayıtları; --corpus-dir times.txt içeren her alt klasörü değerlendirir)\n"
                    "fg_quality [--backend all|cpu|d3d11] [--adapter N|warp] [--scene all|objects,...]\n"
                    "           [--multiplier 2,3,4] [--res WxH] [--pairs N] [--quality Q] [--ci] [--dump DIR]\n"
                    "           [--json [dosya.json]] [--baseline quality_cpu_640.json]\n"
                    "fg_quality --compare [--adapter N|warp] [--res WxH]\n"
                    "fg_quality --compare-stages [--adapter N|warp] [--res WxH]  (tek/iki geçiş bayt eşliği)\n");
        return 0;
    }
    if (args.has("compare-stages")) return runCompareStages(args);
    if (args.has("compare")) return runCompare(args);
    if (args.has("corpus") || args.has("corpus-dir")) return runCorpus(args);

    const bool json = args.has("json");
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
    if (args.has("light")) base.lightInterp = true;  // power saver path
    if (args.has("fallback")) base.fallbackStrength = static_cast<float>(args.getDouble("fallback", 0.0));
    if (args.has("hud")) {
        float x = 0, y = 0, w = 0, h = 0;
        if (std::sscanf(args.get("hud").c_str(), "%f,%f,%f,%f", &x, &y, &w, &h) == 4) {
            base.hudRects[0] = {x / 100.0f, y / 100.0f, (x + w) / 100.0f, (y + h) / 100.0f};
            base.hudRectCount = 1;
        }
    }
    base.adapterIndex = tools::parseAdapter(args);

#if defined(GARLYFG_HAS_D3D11)
    if (args.has("hdr")) {
        if (json || args.has("baseline")) {
            std::fprintf(stderr, "HATA: --json ve --baseline SDR kalite kipi içindir; HDR ile birlikte kullanılamaz.\n");
            return 1;
        }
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
    if (args.has("fps")) {
        // Low frame rate sweep: the same scene speed sampled at each game FPS (60 FPS = the scenes' own step).
        const std::vector<int> fpsList = tools::parseIntList(args.get("fps"), {20, 30, 40, 60});
        std::printf("GarlyFG düşük FPS taraması | %dx%d | %d kare çifti | kalite %s | sahne hızı 60 FPS'e göre\n\n",
                    res.w, res.h, pairs, toString(base.quality));
        tools::Table ft({"Backend", "Sahne", "Oyun FPS", "Çarpan", "GarlyFG PSNR", "SSIM", "Titreme", "Karışım PSNR",
                         "Kopya PSNR", "Kazanç"});
        ThreadPool fpool;
        int bad = 0;
        for (BackendType b : backends) {
            FGSettings s = base;
            s.backend = b;
            std::string err;
            auto fg = createAndInitialize(s, res.w, res.h, &err);
            if (!fg) {
                std::fprintf(stderr, "[%s] başlatılamadı: %s\n", toString(b), err.c_str());
                ++bad;
                continue;
            }
            for (SceneType sc : scenes)
                for (int fps : fpsList)
                    for (int m : mults) {
                        const double step = 60.0 / std::max(1, fps);
                        const QualityResult r = evaluateQuality(*fg, sc, m, pairs, &fpool, 7, args.has("verbose"), false, step);
                        const double gain = r.psnrFG - std::max(r.psnrBlend, r.psnrDup);
                        if (sc != SceneType::SceneCut && gain < 0.0) ++bad;
                        ft.add({fg->name(), toString(sc), std::to_string(fps), std::to_string(m) + "x",
                                tools::f2(r.psnrFG) + " dB", tools::f2(r.ssimFG, "%.4f"), tools::f2(r.flickerFG),
                                tools::f2(r.psnrBlend) + " dB", tools::f2(r.psnrDup) + " dB",
                                tools::f2(gain, "%+.2f dB")});
                    }
        }
        ft.print();
        std::printf("\nKazanç = GarlyFG − en iyi basit yöntem (karışım / kopya). Sentetik sahne: gerçek oyun kalitesinin "
                    "kanıtı değildir.\nSONUÇ: %s\n",
                    bad ? "bazı FPS değerlerinde GarlyFG basit yöntemlerden kötü" : "tüm FPS değerlerinde GarlyFG önde");
        return (args.has("ci") && bad) ? 1 : 0;
    }
    if (!json)
        std::printf("GarlyFG kalite testi | %dx%d | %d kare çifti | kalite %s\n\n", res.w, res.h, pairs,
                    toString(base.quality));
    tools::Table table({"Backend", "Sahne", "Çarpan", "GarlyFG PSNR", "SSIM", "Kenar", "Titreme", "HUD",
                        "Karışım PSNR", "Kenar", "Titreme", "HUD", "Kopya PSNR", "Kazanç", "Kesme", "Durum"});
    std::vector<QualityJsonRecord> jsonRecords;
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
        if (!json) std::printf("[%s] %s\n", fg->name().c_str(), fg->deviceName().c_str());
        for (SceneType sc : scenes) {
            for (int m : mults) {
                const QualityResult r = evaluateQuality(*fg, sc, m, pairs, &pool, 7, args.has("verbose"), args.has("extrapolate"));
                jsonRecords.push_back({toString(fg->type()), r});
                const double gain = r.psnrFG - std::max(r.psnrBlend, r.psnrDup);
                bool pass;
                if (sc == SceneType::SceneCut) {
                    pass = r.sceneCutsDetected == r.pairs && r.psnrFG >= r.psnrDup - 0.05 &&
                           (args.has("extrapolate") || r.psnrFG > r.psnrBlend);
                } else {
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
            const std::string dir = args.get("dump", ".");
            for (SceneType sc : scenes) {
                SyntheticScene scene(sc, res.w, res.h, 7);
                ImageRGBA8 a, bb, gt, out, blend;
                // --dump-fps N: the pair as a game at N FPS would deliver it (scene speed is 60 FPS per unit).
                const double ds = 60.0 / std::max(1, args.getInt("dump-fps", 60));
                scene.render(0, a, &pool);
                scene.render(ds, bb, &pool);
                scene.render(0.5 * ds, gt, &pool);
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
                if (fg->readFlow(fd)) {
                    saveBMP(p + "_5_flow.bmp", visualizeFlow(fd, res.w, res.h));
                    // Raw flow for analysis: int32 grid w, h, float cell size, then w * h * (x, y) floats.
                    if (std::FILE* rf = std::fopen((p + "_5_flow.raw").c_str(), "wb")) {
                        std::fwrite(&fd.gridWidth, 4, 1, rf);
                        std::fwrite(&fd.gridHeight, 4, 1, rf);
                        std::fwrite(&fd.cellSize, 4, 1, rf);
                        std::fwrite(fd.xy.data(), sizeof(float), fd.xy.size(), rf);
                        std::fclose(rf);
                    }
                }
            }
            if (!json) std::printf("  görüntüler yazıldı: %s\n", dir.c_str());
        }
    }
    int baselineFailures = 0;
    if (args.has("baseline")) baselineFailures = checkBaseline(args.get("baseline"), res.w, res.h, jsonRecords);
    if (json) {
        tools::JsonTarget target;
        if (!target.open(args.get("json"))) {
            std::fprintf(stderr, "HATA: JSON dosyası yazılamadı: %s\n", args.get("json").c_str());
            return 1;
        }
        writeQualityJson(target.stream(std::cout), res.w, res.h, pairs, toString(base.quality), jsonRecords);
    } else {
        std::printf("\n");
        table.print();
        std::printf("\nKazanç = GarlyFG PSNR - max(karışım, kopya). Kesme = algılanan sahne kesmesi / çift.\nHUD = sabit katmanlar (sol üst kutu + alt orta altyazı benzeri metin) içindeki PSNR.\n");
        if (failures) std::printf("SONUÇ: %d test başarısız.\n", failures);
        else std::printf("SONUÇ: tüm testler geçti.\n");
    }
    return ((ci || args.has("baseline")) && failures) || baselineFailures ? 1 : 0;
}
