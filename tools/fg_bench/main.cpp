// fg_bench - frame generation performance benchmark.
//
//   fg_bench [--backend all|cpu|d3d11] [--adapter N|warp] [--res 720p,1080p,1440p,4k|WxH,...]
//            [--multiplier 2,3,4] [--quality performance,balanced,quality|all] [--iters N]
//            [--csv out.csv] [--json [out.json]]

#include <cstdio>
#include <iostream>

#include "json_report.hpp"
#include "tool_common.hpp"

using namespace gfg;

int main(int argc, char** argv) {
    tools::initConsole();
    tools::Args args(argc, argv);
    if (args.has("help") || args.has("h")) {
        std::printf("fg_bench [--backend all|cpu|d3d11] [--adapter N|warp] [--res 720p,1080p,...]\n"
                    "         [--multiplier 2,3,4] [--quality balanced|all|...] [--iters N] [--csv dosya.csv]\n"
                    "         [--json [dosya.json]] [--scene objects|pan|rotate|fast|scenecut]\n");
        return 0;
    }
    const bool json = args.has("json");
    const auto backends = tools::parseBackends(args.get("backend", "all"));
    const auto resList = tools::parseResList(args.get("res"), {{1280, 720}, {1920, 1080}, {2560, 1440}});
    const auto mults = tools::parseIntList(args.get("multiplier"), {2, 3, 4});
    SceneType benchScene = SceneType::Objects;
    if (args.has("scene") && !parseScene(args.get("scene"), benchScene)) {
        std::fprintf(stderr, "geçersiz sahne: %s\n", args.get("scene").c_str());
        return 1;
    }
    std::vector<QualityPreset> qualities;
    const std::string qs = args.get("quality", "balanced");
    if (qs == "all") qualities = {QualityPreset::Performance, QualityPreset::Balanced, QualityPreset::Quality};
    else
        for (auto& q : tools::split(qs)) {
            QualityPreset p;
            if (parseQuality(q, p)) qualities.push_back(p);
        }
    const int adapter = tools::parseAdapter(args);

    if (!json) std::printf("GarlyFG benchmark (%s)\n\n", GARLYFG_VERSION_STRING);
    tools::Table table({"Backend", "Cihaz", "Çözünürlük", "Kalite", "Çarpan", "Yükleme ms", "Hareket ms",
                        "Ara kare ms", "İş yükü ms", "Duvar ms", "Maks temel FPS", "Maks çıkış FPS"});
    std::FILE* csv = nullptr;
    if (args.has("csv")) {
        csv = std::fopen(args.get("csv").c_str(), "w");
        if (csv)
            std::fprintf(csv, "backend,device,width,height,quality,multiplier,upload_ms,motion_ms,interp_ms,work_ms,"
                              "wall_ms,max_base_fps,max_output_fps,gpu_times\n");
    }
    tools::JsonTarget jsonTarget;
    if (json && !jsonTarget.open(args.get("json"))) {
        std::fprintf(stderr, "HATA: JSON dosyası yazılamadı: %s\n", args.get("json").c_str());
        return 1;
    }
    std::ostream* jsonOut = json ? &jsonTarget.stream(std::cout) : nullptr;
    if (jsonOut)
        *jsonOut << "{\n  \"schema\": 1,\n  \"suite\": \"performance\",\n  \"scene\": "
                 << tools::jsonString(toString(benchScene)) << ",\n  \"results\": [\n";
    bool firstJson = true;

    ThreadPool pool;
    int failures = 0;
    for (BackendType b : backends) {
        for (QualityPreset q : qualities) {
            for (const auto& r : resList) {
                FGSettings s;
                s.backend = b;
                s.quality = q;
                s.adapterIndex = adapter;
                s.profileStages = args.has("stages");
                s.flowLevel = args.getInt("flow-level", -1);
                s.neuralRefine = args.has("neural");
                std::string err;
                auto fg = createAndInitialize(s, r.w, r.h, &err);
                if (!fg) {
                    std::fprintf(stderr, "[%s] %dx%d başlatılamadı: %s\n", toString(b), r.w, r.h, err.c_str());
                    ++failures;
                    continue;
                }
                const int iters = args.getInt("iters", fg->type() == BackendType::CPU ? 4 : 60);
                for (int m : mults) {
                    const BenchResult br = benchmark(*fg, m, iters, &pool, benchScene);
                    if (args.has("stages") && !json) {
                        const InterpStats& st = fg->stats();
                        std::printf("  aşamalar %dx%d %s: piramit %.3f | ileri akış %.3f | geri akış %.3f | "
                                    "tutarlılık %.3f | ara kare %.3f ms\n",
                                    r.w, r.h, toString(q), st.stagePyramidMs, st.stageFlowFwdMs, st.stageFlowBwdMs,
                                    st.stageConsistencyMs, br.interpMs);
                        std::printf("result stage=1 pyramid_ms=%.4f flowf_ms=%.4f flowb_ms=%.4f cons_ms=%.4f "
                                    "interp_ms=%.4f\n",
                                    st.stagePyramidMs, st.stageFlowFwdMs, st.stageFlowBwdMs, st.stageConsistencyMs,
                                    br.interpMs);
                    }
                    if (args.has("machine") && !json)
                        std::printf("result backend=%s width=%d height=%d mult=%d motion_ms=%.4f interp_ms=%.4f "
                                    "work_ms=%.4f wall_ms=%.4f\n",
                                    toString(fg->type()), r.w, r.h, m, br.motionMs, br.interpMs, br.perRealFrameMs,
                                    br.wallPerRealMs);
                    table.add({fg->name(), fg->deviceName(), std::to_string(r.w) + "x" + std::to_string(r.h),
                               toString(q), std::to_string(m) + "x", tools::f2(br.uploadMs, "%.3f"),
                               tools::f2(br.motionMs, "%.3f"), tools::f2(br.interpMs, "%.3f"),
                               tools::f2(br.perRealFrameMs, "%.3f"), tools::f2(br.wallPerRealMs, "%.3f"),
                               tools::f2(br.maxBaseFps, "%.0f"), tools::f2(br.maxOutputFps, "%.0f")});
                    if (csv)
                        std::fprintf(csv, "%s,\"%s\",%d,%d,%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.1f,%.1f,%d\n",
                                     toString(fg->type()), fg->deviceName().c_str(), r.w, r.h, toString(q), m,
                                     br.uploadMs, br.motionMs, br.interpMs, br.perRealFrameMs, br.wallPerRealMs,
                                     br.maxBaseFps, br.maxOutputFps, br.gpuTimes ? 1 : 0);
                    if (jsonOut) {
                        *jsonOut << (firstJson ? "    " : ",\n    ") << "{\"backend\": "
                                 << tools::jsonString(toString(fg->type())) << ", \"device\": "
                                 << tools::jsonString(fg->deviceName()) << ", \"width\": " << r.w
                                 << ", \"height\": " << r.h << ", \"quality\": " << tools::jsonString(toString(q))
                                 << ", \"multiplier\": " << m << ", \"iterations\": " << iters
                                 << ", \"upload_ms\": " << tools::jsonNumber(br.uploadMs) << ", \"motion_ms\": "
                                 << tools::jsonNumber(br.motionMs) << ", \"interp_ms\": " << tools::jsonNumber(br.interpMs)
                                 << ", \"work_ms\": " << tools::jsonNumber(br.perRealFrameMs) << ", \"wall_ms\": "
                                 << tools::jsonNumber(br.wallPerRealMs) << ", \"max_base_fps\": "
                                 << tools::jsonNumber(br.maxBaseFps) << ", \"max_output_fps\": "
                                 << tools::jsonNumber(br.maxOutputFps) << ", \"gpu_times\": "
                                 << (br.gpuTimes ? "true" : "false") << "}";
                        firstJson = false;
                    }
                }
            }
        }
    }
    if (jsonOut) *jsonOut << "\n  ]\n}\n";
    if (!args.has("machine") && !json) table.print();
    if (!json)
        std::printf("\nNot: GPU süreleri her aşamadan sonra GPU senkronize edilerek ölçülür (geri okuma hariç).\n"
                    "     'Yükleme' = karenin CPU'dan GPU'ya kopyası; oyun yakalamada kare zaten GPU'dadır.\n"
                    "     'Maks temel FPS' = 1000 / (hareket + (çarpan-1) * ara kare).\n");
    if (csv) std::fclose(csv);
    return failures == 0 ? 0 : 1;
}
