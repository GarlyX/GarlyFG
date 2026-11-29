#include "garlyfg/gpu_info.hpp"

#if defined(GARLYFG_HAS_D3D11)  // DXGI adapter enumeration needs the D3D11 / DXGI libraries
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#endif

namespace gfg {

const char* vendorName(uint32_t vendorId) {
    switch (vendorId) {
        case 0x10DE: return "NVIDIA";
        case 0x1002:
        case 0x1022: return "AMD";
        case 0x8086: return "Intel";
        case 0x5143: return "Qualcomm";
        case 0x1414: return "Microsoft";
        case 0x13B5: return "ARM";
        case 0x106B: return "Apple";
        default: return "Bilinmeyen";
    }
}

#if defined(GARLYFG_HAS_D3D11)  // DXGI adapter enumeration needs the D3D11 / DXGI libraries

namespace {

std::string narrow(const wchar_t* w) {
    if (!w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

const char* featureLevelString(D3D_FEATURE_LEVEL fl) {
    switch (fl) {
        case D3D_FEATURE_LEVEL_12_2: return "12_2";
        case D3D_FEATURE_LEVEL_12_1: return "12_1";
        case D3D_FEATURE_LEVEL_12_0: return "12_0";
        case D3D_FEATURE_LEVEL_11_1: return "11_1";
        case D3D_FEATURE_LEVEL_11_0: return "11_0";
        case D3D_FEATURE_LEVEL_10_1: return "10_1";
        case D3D_FEATURE_LEVEL_10_0: return "10_0";
        default: return "9_x";
    }
}

}  // namespace

std::vector<AdapterInfo> enumerateAdapters() {
    using Microsoft::WRL::ComPtr;
    std::vector<AdapterInfo> list;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return list;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        AdapterInfo info;
        info.index = static_cast<int>(i);
        info.name = narrow(desc.Description);
        info.vendorId = desc.VendorId;
        info.deviceId = desc.DeviceId;
        info.vendorName = vendorName(desc.VendorId);
        info.dedicatedVideoMemory = desc.DedicatedVideoMemory;
        info.sharedSystemMemory = desc.SharedSystemMemory;
        info.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;

        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0,
                                            D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                            D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL got{};
        HRESULT hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels,
                                       static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, nullptr, &got, nullptr);
        if (hr == E_INVALIDARG) {  // older runtimes reject 12_x in the list
            hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels + 3, 4,
                                   D3D11_SDK_VERSION, nullptr, &got, nullptr);
        }
        if (SUCCEEDED(hr)) {
            info.maxFeatureLevel = featureLevelString(got);
            info.computeCapable = got >= D3D_FEATURE_LEVEL_11_0;
        }
        list.push_back(info);
        adapter.Reset();
    }
    return list;
}

uint64_t processVideoMemoryUsage() {
    using Microsoft::WRL::ComPtr;
    static ComPtr<IDXGIFactory1> factory;  // created once: the live session asks every second
    if (!factory && FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return 0;
    uint64_t total = 0;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        ComPtr<IDXGIAdapter3> a3;
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (SUCCEEDED(adapter.As(&a3)) &&
            SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
            total += info.CurrentUsage;
        adapter.Reset();
    }
    return total;
}

#else

std::vector<AdapterInfo> enumerateAdapters() { return {}; }
uint64_t processVideoMemoryUsage() { return 0; }

#endif

}  // namespace gfg
