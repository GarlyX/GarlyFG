#include "garlyfg/gpu_info.hpp"
#include "garlyfg/interpolator.hpp"

#include "cpu/cpu_interpolator.hpp"

#if defined(GARLYFG_HAS_D3D11)
#include "d3d11/d3d11_interpolator.hpp"
#endif

namespace gfg {

std::vector<BackendType> compiledBackends() {
    std::vector<BackendType> b{BackendType::CPU};
#if defined(GARLYFG_HAS_D3D11)
    b.push_back(BackendType::D3D11);
#endif
    return b;
}

std::unique_ptr<IFrameInterpolator> createInterpolator(const FGSettings& s, std::string* error) {
    (void)error;
    switch (s.backend) {
        case BackendType::CPU:
            return std::make_unique<CpuInterpolator>();
        case BackendType::D3D11:
#if defined(GARLYFG_HAS_D3D11)
            return std::make_unique<D3D11Interpolator>();
#else
            if (error) *error = "D3D11 backend bu derlemede yok";
            return nullptr;
#endif
        case BackendType::Auto:
        default: {
#if defined(GARLYFG_HAS_D3D11)
            for (const auto& a : enumerateAdapters())
                if (a.computeCapable && !a.software) return std::make_unique<D3D11Interpolator>();
#endif
            return std::make_unique<CpuInterpolator>();
        }
    }
}

std::unique_ptr<IFrameInterpolator> createAndInitialize(const FGSettings& s, int width, int height,
                                                        std::string* error) {
    auto fg = createInterpolator(s, error);
    if (fg && fg->initialize(width, height, s, error)) return fg;
    if (s.backend == BackendType::Auto && (!fg || fg->type() != BackendType::CPU)) {
        // GPU path failed: fall back to the CPU reference implementation.
        fg = std::make_unique<CpuInterpolator>();
        if (fg->initialize(width, height, s, error)) return fg;
    }
    return nullptr;
}

}  // namespace gfg
