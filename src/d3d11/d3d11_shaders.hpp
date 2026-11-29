#pragma once
// HLSL sources of the GarlyFG compute kernels (compiled at runtime with D3DCompile, cs_5_0).

namespace gfg::d3d11shaders {

extern const char* const kCommon;
extern const char* const kLuma;
extern const char* const kDown;
extern const char* const kMotion;
extern const char* const kMedian;
extern const char* const kConsistency;
extern const char* const kInterp;
extern const char* const kNeural;
extern const char* const kFence;

}  // namespace gfg::d3d11shaders
