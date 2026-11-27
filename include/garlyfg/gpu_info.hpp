#pragma once
// GPU adapter enumeration (DXGI on Windows). Used to pick adapters and by fg_gpuinfo.

#include <cstdint>
#include <string>
#include <vector>

namespace gfg {

struct AdapterInfo {
    int index = 0;
    std::string name;
    uint32_t vendorId = 0;
    uint32_t deviceId = 0;
    std::string vendorName;
    uint64_t dedicatedVideoMemory = 0;
    uint64_t sharedSystemMemory = 0;
    bool software = false;
    std::string maxFeatureLevel;  // e.g. "12_1"; empty if D3D11 device creation failed
    bool computeCapable = false;  // feature level >= 11_0 (cs_5_0)
};

std::vector<AdapterInfo> enumerateAdapters();
const char* vendorName(uint32_t vendorId);

}  // namespace gfg
