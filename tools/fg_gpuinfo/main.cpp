// fg_gpuinfo - lists graphics adapters and verifies that GarlyFG runs on each of them.
//
//   fg_gpuinfo              list adapters
//   fg_gpuinfo --selftest   also run frame generation on every adapter (+ WARP) and compare to CPU

#include <cstdio>

#include "tool_common.hpp"

using namespace gfg;

namespace {

bool selftest(int adapterIndex, const char* label) {
#if !defined(GARLYFG_HAS_D3D11)
    (void)adapterIndex;
    (void)label;
    return true;
#else
    constexpr int W = 480, H = 270;
    FGSettings s;
    s.backend = BackendType::D3D11;
    s.adapterIndex = adapterIndex;
    std::string err;
    auto gpu = createAndInitialize(s, W, H, &err);
    if (!gpu) {
        std::printf("    %-28s ✗ başlatılamadı: %s\n", label, err.c_str());
        return false;
    }
    s.backend = BackendType::CPU;
    auto cpu = createAndInitialize(s, W, H, &err);
    ThreadPool pool;
    SyntheticScene scene(SceneType::Objects, W, H, 3);
    ImageRGBA8 a, b, gt, og, oc;
    scene.render(0, a, &pool);
    scene.render(1, b, &pool);
    scene.render(0.5, gt, &pool);
    gpu->setFrames(a, b);
    Timer t;
    gpu->interpolate(0.5f, &og);
    const double ms = t.ms();
    cpu->setFrames(a, b);
    cpu->interpolate(0.5f, &oc);
    const double pg = psnr(og, gt), pc = psnr(og, oc);
    const bool ok = pc >= 30.0 && pg > 20.0;
    std::printf("    %-28s %s gerçeğe PSNR %.2f dB | CPU ile tutarlılık %.2f dB | ilk kare %.1f ms\n", label,
                ok ? "✓ GarlyFG uyumlu" : "✗ SORUNLU", pg, pc, ms);
    return ok;
#endif
}

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    tools::Args args(argc, argv);
    const auto adapters = enumerateAdapters();
    std::printf("GarlyFG GPU bilgisi | derlenen backend'ler:");
    for (auto b : compiledBackends()) std::printf(" %s", toString(b));
    std::printf("\n\n");
    if (adapters.empty()) std::printf("DXGI adaptörü bulunamadı (bu platformda sadece CPU backend çalışır).\n");
    tools::Table table({"#", "Ad", "Üretici", "VendorID", "VRAM", "Paylaşılan", "Maks FL", "Compute (FL11)"});
    for (const auto& a : adapters) {
        char vid[16];
        std::snprintf(vid, sizeof(vid), "0x%04X", a.vendorId);
        table.add({std::to_string(a.index), a.name + (a.software ? " (yazılım)" : ""), a.vendorName, vid,
                   tools::f2(a.dedicatedVideoMemory / 1048576.0, "%.0f MB"),
                   tools::f2(a.sharedSystemMemory / 1048576.0, "%.0f MB"),
                   a.maxFeatureLevel.empty() ? "-" : a.maxFeatureLevel, a.computeCapable ? "evet" : "hayır"});
    }
    if (!adapters.empty()) table.print();

    if (!args.has("selftest")) {
        std::printf("\nHer adaptörde gerçek frame generation testi için: fg_gpuinfo --selftest\n");
        return 0;
    }
    std::printf("\nSelftest (480x270, objects sahnesi, t=0.5):\n");
    bool anyHardwareOk = false, allOk = true;
    for (const auto& a : adapters) {
        if (!a.computeCapable) continue;
        const std::string label = "#" + std::to_string(a.index) + " " + a.name.substr(0, 24);
        const bool ok = selftest(a.index, label.c_str());
        allOk = allOk && ok;
        anyHardwareOk = anyHardwareOk || (ok && !a.software);
    }
    const bool warpOk = selftest(kAdapterWarp, "WARP (yazılım)");
    allOk = allOk && warpOk;
    std::printf("\nSONUC: %s%s\n", allOk ? "tüm adaptörlerde çalışıyor" : "bazı adaptörlerde sorun var",
                anyHardwareOk ? "" : " (donanım GPU testi yapılamadı)");
    return allOk ? 0 : 1;
}
