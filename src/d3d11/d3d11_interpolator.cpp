#include "d3d11/d3d11_interpolator.hpp"

#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <timeapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>
#include <string>
#include <thread>

#include "d3d11/d3d11_shaders.hpp"
#include "nn/refine.hpp"
#include "garlyfg/gpu_info.hpp"
#include "garlyfg/timer.hpp"

namespace gfg {

namespace {

std::string hrString(HRESULT hr) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

int divUp(int a, int b) { return (a + b - 1) / b; }

// --- compiled shader cache ------------------------------------------------------------------
// D3DCompile of the 7 kernels takes ~1 s; the bytecode is cached in
// %LOCALAPPDATA%/GarlyFG/shadercache/<hash>.cso keyed by source + entry + profile + flags.
// GARLYFG_NO_SHADER_CACHE=1 disables it.
constexpr const char* kShaderCacheVersion = "garlyfg-cs-v1";

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

std::string shaderCacheDir() {
    const char* env = std::getenv("GARLYFG_NO_SHADER_CACHE");
    if (env && env[0] == '1') return {};
    const char* base = std::getenv("LOCALAPPDATA");
    if (!base) return {};
    const std::string root = std::string(base) + "/GarlyFG";
    CreateDirectoryA(root.c_str(), nullptr);
    const std::string dir = root + "/shadercache";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir;
}

bool readFile(const std::string& path, std::vector<char>& out) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? static_cast<size_t>(n) : 0);
    const bool ok = n > 0 && std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

void writeFile(const std::string& path, const void* data, size_t size) {
    const std::string tmp = path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    const bool ok = std::fwrite(data, 1, size, f) == size;
    std::fclose(f);
    if (ok) MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    else std::remove(tmp.c_str());
}

}  // namespace

D3D11Interpolator::D3D11Interpolator() {
    // GPU drivers sleep inside query/map waits. With the default 15.6 ms OS timer tick every
    // wait rounds up to a whole tick, which is fatal for frame generation (budget 4-16 ms).
    timeBeginPeriod(1);
}

D3D11Interpolator::~D3D11Interpolator() {
    if (ctx_) {
        ctx_->ClearState();
        ctx_->Flush();
    }
    timeEndPeriod(1);
}

namespace {
struct SharedDevice {
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    std::string name;
};
// Held while a shared device is created: a session waits for a prewarm in progress (up to 15 s, then creates its
// own device), and stop() never blocks on it (a thread stuck in creation may hold it).
std::timed_mutex g_sharedMutex;
std::map<int, SharedDevice> g_shared;
std::atomic<bool> g_dropPending{false};
}  // namespace

bool D3D11Interpolator::prewarmSharedDevice(int adapterIndex, std::string* error) {
    D3D11Interpolator fg;
    fg.settings_.adapterIndex = adapterIndex;
    fg.sharedDevice_ = true;
    const bool ok = fg.createDevice(error);
    // Fill the shader cache too: compiled at the first game mode start this took 15-20 s (the shaders were cold) while
    // the player waited in the game. Only the device (free-threaded) and D3DCompile are used here, never the context,
    // so a session starting meanwhile is not disturbed; it finds the cache files or compiles the rest itself.
    if (ok) fg.compileShaders(nullptr, false);
    fg.ctx_.Reset();  // the destructor must not clear state of a context a session may already be using
    fg.device_.Reset();
    return ok;
}

void D3D11Interpolator::dropSharedDevices() {
    if (g_sharedMutex.try_lock()) {
        g_shared.clear();
        g_sharedMutex.unlock();
    } else {
        g_dropPending = true;
    }
}

bool D3D11Interpolator::createDevice(std::string* error) {
    const bool debugLayer = [] {
        const char* dbg = std::getenv("GARLYFG_D3D_DEBUG");
        return dbg && dbg[0] == '1';
    }();
    std::unique_lock<std::timed_mutex> lk(g_sharedMutex, std::defer_lock);
    if (sharedDevice_ && !debugLayer && lk.try_lock_for(std::chrono::seconds(15))) {
        if (g_dropPending.exchange(false)) g_shared.clear();
        auto it = g_shared.find(settings_.adapterIndex);
        if (it != g_shared.end()) {
            if (SUCCEEDED(it->second.device->GetDeviceRemovedReason())) {
                device_ = it->second.device;
                ctx_ = it->second.context;
                adapterName_ = it->second.name;
                return true;
            }
            g_shared.erase(it);  // removed (driver reset): create a new one
        }
    }
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    // BGRA support is required to share the device with Windows.Graphics.Capture / DirectComposition.
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if (const char* dbg = std::getenv("GARLYFG_D3D_DEBUG"); dbg && dbg[0] == '1') flags |= D3D11_CREATE_DEVICE_DEBUG;

    HRESULT hr = E_FAIL;
    D3D_FEATURE_LEVEL got{};
    if (settings_.adapterIndex == kAdapterWarp) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, 2, D3D11_SDK_VERSION, &device_,
                               &got, &ctx_);
        adapterName_ = "Microsoft WARP (yazılım)";
    } else {
        ComPtr<IDXGIFactory1> factory;
        hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (FAILED(hr)) {
            if (error) *error = "CreateDXGIFactory1 başarısız " + hrString(hr);
            return false;
        }
        ComPtr<IDXGIAdapter1> chosen;
        if (settings_.adapterIndex >= 0) {
            if (factory->EnumAdapters1(static_cast<UINT>(settings_.adapterIndex), &chosen) == DXGI_ERROR_NOT_FOUND) {
                if (error) *error = "adaptör bulunamadı: #" + std::to_string(settings_.adapterIndex);
                return false;
            }
        } else {
            // Pick the hardware adapter with the most dedicated VRAM (discrete GPU first).
            SIZE_T bestMem = 0;
            ComPtr<IDXGIAdapter1> a;
            for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
                DXGI_ADAPTER_DESC1 d{};
                a->GetDesc1(&d);
                if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) { a.Reset(); continue; }
                if (!chosen || d.DedicatedVideoMemory > bestMem) {
                    // Ensure FL 11_0 is available on this adapter.
                    if (SUCCEEDED(D3D11CreateDevice(a.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, 2,
                                                    D3D11_SDK_VERSION, nullptr, nullptr, nullptr))) {
                        chosen = a;
                        bestMem = d.DedicatedVideoMemory;
                    }
                }
                a.Reset();
            }
            if (!chosen) {
                if (error) *error = "DX11 (FL 11_0) destekli donanım GPU bulunamadı";
                return false;
            }
        }
        DXGI_ADAPTER_DESC1 desc{};
        chosen->GetDesc1(&desc);
        adapterName_ = narrow(desc.Description) + " [" + vendorName(desc.VendorId) + "]";
        hr = D3D11CreateDevice(chosen.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, levels, 2, D3D11_SDK_VERSION,
                               &device_, &got, &ctx_);
    }
    if (FAILED(hr)) {
        if (error) *error = "D3D11CreateDevice başarısız " + hrString(hr);
        return false;
    }
    if (lk.owns_lock()) g_shared[settings_.adapterIndex] = SharedDevice{device_, ctx_, adapterName_};
    return true;
}

// neural = false: the frame generation kernels only; true: also the (optional) neural refinement kernels, which
// take longer to compile than all others together and are not needed while the feature is off.
// All kernels of a device must come from ONE call: neural kernels created by a separate, later call (identical
// bytecode) produced a black refined frame on NVIDIA and WARP; the cause is not understood.
bool D3D11Interpolator::compileShaders(std::string* error, bool neural) {
    struct Item {
        const char* name;
        const char* src;
        const char* entry;
        ComPtr<ID3D11ComputeShader>* out;
    };
    const Item all[] = {
        {"luma", d3d11shaders::kLuma, "main", &csLuma_},
        {"down", d3d11shaders::kDown, "main", &csDown_},
        {"search", d3d11shaders::kMotion, "SearchMain", &csSearch_},
        {"propagate", d3d11shaders::kMotion, "PropagateMain", &csPropagate_},
        {"median", d3d11shaders::kMedian, "main", &csMedian_},
        {"consistency", d3d11shaders::kConsistency, "main", &csConsistency_},
        {"interp", d3d11shaders::kInterp, "main", &csInterp_},
        {"interp_candidate", d3d11shaders::kInterp, "CandidateMain", &csCandidate_},
        {"interp_sample", d3d11shaders::kInterp, "SampleMain", &csSample_},
        {"static", d3d11shaders::kInterp, "StaticMain", &csStatic_},
        {"fence", d3d11shaders::kFence, "main", &csFence_},
        {"nn_hidden", d3d11shaders::kNeural, "HiddenMain", &csNnHidden_},
        {"nn_output", d3d11shaders::kNeural, "OutputMain", &csNnOutput_},
    };
    std::vector<Item> items;
    for (const Item& it : all)
        if (neural || it.src != d3d11shaders::kNeural) items.push_back(it);
    const size_t kCount = items.size();
    const std::string cacheDir = shaderCacheDir();
    struct Result {
        std::vector<char> bytecode;
        std::string error;
        std::string cachePath;
        bool fromCache = false;
    };
    std::vector<Result> results(kCount);
    // Cache hits are read directly; misses are compiled in parallel (D3DCompile is thread safe).
    std::vector<std::thread> workers;
    for (size_t i = 0; i < kCount; ++i) {
        const Item& it = items[i];
        Result& r = results[i];
        const std::string src = std::string(d3d11shaders::kCommon) + it.src;
        if (!cacheDir.empty()) {
            char name[32];
            std::snprintf(name, sizeof(name), "%016llx.cso",
                          static_cast<unsigned long long>(fnv1a(std::string(kShaderCacheVersion) + "|" + it.entry +
                                                               "|cs_5_0|O3|" + src)));
            r.cachePath = cacheDir + "/" + name;
            if (readFile(r.cachePath, r.bytecode)) {
                r.fromCache = true;
                continue;
            }
        }
        workers.emplace_back([&it, &r, src] {
            ComPtr<ID3DBlob> code, errs;
            const HRESULT hr = D3DCompile(src.data(), src.size(), it.name, nullptr, nullptr, it.entry, "cs_5_0",
                                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errs);
            if (FAILED(hr)) {
                r.error = std::string("shader derleme hatası (") + it.name + "): ";
                if (errs) r.error += static_cast<const char*>(errs->GetBufferPointer());
                return;
            }
            const char* p = static_cast<const char*>(code->GetBufferPointer());
            r.bytecode.assign(p, p + code->GetBufferSize());
        });
    }
    for (auto& w : workers) w.join();
    for (size_t i = 0; i < kCount; ++i) {
        Result& r = results[i];
        if (!r.error.empty()) {
            if (error) *error = r.error;
            return false;
        }
        HRESULT hr = device_->CreateComputeShader(r.bytecode.data(), r.bytecode.size(), nullptr,
                                                  items[i].out->GetAddressOf());
        if (FAILED(hr) && r.fromCache) {
            // Corrupt / stale cache entry: recompile this one kernel.
            std::remove(r.cachePath.c_str());
            const std::string src = std::string(d3d11shaders::kCommon) + items[i].src;
            ComPtr<ID3DBlob> code, errs;
            if (SUCCEEDED(D3DCompile(src.data(), src.size(), items[i].name, nullptr, nullptr, items[i].entry, "cs_5_0",
                                     D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errs))) {
                const char* p = static_cast<const char*>(code->GetBufferPointer());
                r.bytecode.assign(p, p + code->GetBufferSize());
                r.fromCache = false;
                hr = device_->CreateComputeShader(r.bytecode.data(), r.bytecode.size(), nullptr,
                                                  items[i].out->GetAddressOf());
            }
        }
        if (FAILED(hr)) {
            if (error) *error = std::string("CreateComputeShader başarısız: ") + items[i].name;
            return false;
        }
        if (!r.fromCache && !r.cachePath.empty()) writeFile(r.cachePath, r.bytecode.data(), r.bytecode.size());
    }
    return true;
}

bool D3D11Interpolator::createTexture(int w, int h, DXGI_FORMAT fmt, bool uav, Tex& out, std::string* error) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width = static_cast<UINT>(w);
    d.Height = static_cast<UINT>(h);
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = fmt;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | (uav ? D3D11_BIND_UNORDERED_ACCESS : 0);
    out = Tex{};
    out.w = w;
    out.h = h;
    HRESULT hr = device_->CreateTexture2D(&d, nullptr, &out.tex);
    if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(out.tex.Get(), nullptr, &out.srv);
    if (SUCCEEDED(hr) && uav) hr = device_->CreateUnorderedAccessView(out.tex.Get(), nullptr, &out.uav);
    if (FAILED(hr)) {
        if (error) *error = "texture oluşturulamadı " + std::to_string(w) + "x" + std::to_string(h) + " " + hrString(hr);
        return false;
    }
    return true;
}

bool D3D11Interpolator::createResources(std::string* error) {
    const MotionParams& P = params_;
    for (int s = 0; s < 2; ++s) {
        if (!createTexture(width_, height_, colorFormat_, false, color_[s], error)) return false;
        luma_[s].assign(P.levels, Tex{});
        int w = width_, h = height_;
        for (int l = 0; l < P.levels; ++l) {
            // R16F halves the bandwidth of every SAD / candidate test; the CPU reference rounds identically.
            if (!createTexture(w, h, DXGI_FORMAT_R16_FLOAT, true, luma_[s][l], error)) return false;
            w = std::max(1, w / 2);
            h = std::max(1, h / 2);
        }
    }
    flowStaging_.Reset();
    flowLevels_.assign(P.levels, Tex{});
    for (int l = P.finestLevel; l < P.levels; ++l) {
        const int gw = divUp(luma_[0][l].w, P.blockSize), gh = divUp(luma_[0][l].h, P.blockSize);
        if (!createTexture(gw, gh, DXGI_FORMAT_R32G32B32A32_FLOAT, true, flowLevels_[l], error)) return false;
    }
    const Tex& fin = flowLevels_[P.finestLevel];
    if (!createTexture(fin.w, fin.h, DXGI_FORMAT_R32G32B32A32_FLOAT, true, medF_, error)) return false;
    if (!createTexture(fin.w, fin.h, DXGI_FORMAT_R32G32B32A32_FLOAT, true, search_, error)) return false;
    if (!createTexture(fin.w, fin.h, DXGI_FORMAT_R16G16_FLOAT, true, medF16_, error)) return false;
    if (!createTexture(width_, height_, DXGI_FORMAT_R8_UNORM, true, static_, error)) return false;
    if (!createTexture(fin.w, fin.h, DXGI_FORMAT_R8_UNORM, true, conf_, error)) return false;
    if (!createTexture(fin.w, fin.h, DXGI_FORMAT_R16G16_FLOAT, true, medB16_, error)) return false;
    if (!createTexture(fin.w, fin.h, DXGI_FORMAT_R32G32B32A32_FLOAT, false, prevF_, error)) return false;
    if (!createTexture(fin.w, fin.h, DXGI_FORMAT_R32G32B32A32_FLOAT, false, prevB_, error)) return false;
    if (!createTexture(fin.w, fin.h, DXGI_FORMAT_R32G32B32A32_FLOAT, true, medB_, error)) return false;
    if (!createTexture(width_, height_, hdr() ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM, true, out_,
                       error))
        return false;

    final_ = &out_;
    if (settings_.profileStages &&
        !createTexture(width_, height_, DXGI_FORMAT_R32G32B32A32_FLOAT, true, candidate_, error))
        return false;
    if (settings_.neuralRefine && !hdr() && !params_.light && !createNeural(error)) return false;

    D3D11_TEXTURE2D_DESC sd{};
    out_.tex->GetDesc(&sd);
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device_->CreateTexture2D(&sd, nullptr, &outStaging_))) {
        if (error) *error = "staging texture oluşturulamadı";
        return false;
    }

    // Selection hysteresis state: one float2 per output pixel, cleared to "none" by reset().
    {
        D3D11_BUFFER_DESC pd{};
        pd.ByteWidth = static_cast<UINT>(width_) * static_cast<UINT>(height_) * 8u;
        pd.Usage = D3D11_USAGE_DEFAULT;
        pd.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
        pd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        D3D11_UNORDERED_ACCESS_VIEW_DESC pu{};
        pu.Format = DXGI_FORMAT_R32_TYPELESS;
        pu.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        pu.Buffer.NumElements = pd.ByteWidth / 4u;
        pu.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
        D3D11_SHADER_RESOURCE_VIEW_DESC ps{};
        ps.Format = DXGI_FORMAT_R32_TYPELESS;
        ps.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
        ps.BufferEx.NumElements = pd.ByteWidth / 4u;
        ps.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
        for (int i = 0; i < 2; ++i) {
            selUav_[i].Reset();
            selSrv_[i].Reset();
            selBuf_[i].Reset();
            if (FAILED(device_->CreateBuffer(&pd, nullptr, &selBuf_[i])) ||
                FAILED(device_->CreateUnorderedAccessView(selBuf_[i].Get(), &pu, &selUav_[i])) ||
                FAILED(device_->CreateShaderResourceView(selBuf_[i].Get(), &ps, &selSrv_[i]))) {
                if (error) *error = "seçim geçmişi tamponu oluşturulamadı";
                return false;
            }
        }
    }

    // [0] block cost sum * 1024, [1] inconsistent blocks, [2] rescues, [3] rescue-eligible blocks.
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = 16;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    if (FAILED(device_->CreateBuffer(&bd, nullptr, &statsBuf_))) {
        if (error) *error = "stats buffer oluşturulamadı";
        return false;
    }
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
    ud.Format = DXGI_FORMAT_R32_TYPELESS;
    ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    ud.Buffer.NumElements = 4;
    ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
    if (FAILED(device_->CreateUnorderedAccessView(statsBuf_.Get(), &ud, &statsUav_))) {
        if (error) *error = "stats UAV oluşturulamadı";
        return false;
    }
    if (FAILED(device_->CreateBuffer(&bd, nullptr, &fenceBuf_)) ||
        FAILED(device_->CreateUnorderedAccessView(fenceBuf_.Get(), &ud, &fenceUav_))) {
        if (error) *error = "fence buffer oluşturulamadı";
        return false;
    }
    D3D11_BUFFER_DESC sbd{};
    sbd.ByteWidth = 16;
    sbd.Usage = D3D11_USAGE_STAGING;
    sbd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device_->CreateBuffer(&sbd, nullptr, &statsStaging_))) {
        if (error) *error = "stats staging oluşturulamadı";
        return false;
    }

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(Constants);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&cbd, nullptr, &cb_))) {
        if (error) *error = "constant buffer oluşturulamadı";
        return false;
    }

    D3D11_SAMPLER_DESC smp{};
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    smp.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device_->CreateSamplerState(&smp, &linear_))) {
        if (error) *error = "sampler oluşturulamadı";
        return false;
    }

    D3D11_QUERY_DESC qd{D3D11_QUERY_EVENT, 0};
    if (FAILED(device_->CreateQuery(&qd, &event_))) {
        if (error) *error = "event query oluşturulamadı";
        return false;
    }
    return true;
}

bool D3D11Interpolator::initialize(int width, int height, const FGSettings& s, std::string* error) {
    if (width < 16 || height < 16) {
        if (error) *error = "çözünürlük çok küçük (min 16x16)";
        return false;
    }
    width_ = width;
    height_ = height;
    settings_ = s;
    params_ = resolveMotionParams(s, width, height);
    if (!device_ && !createDevice(error)) return false;
    const bool wantNeural = s.neuralRefine && colorFormat_ != DXGI_FORMAT_R16G16B16A16_FLOAT;
    if ((!csLuma_ || (wantNeural && !csNnHidden_)) && !compileShaders(error, wantNeural)) return false;
    if (!createResources(error)) return false;
    reset();
    return true;
}

void D3D11Interpolator::reset() {
    hasTemporal_ = false;
    count_ = 0;
    newest_ = 1;
    stats_ = InterpStats{};
    statsPending_ = false;
    if (tsCur_ >= 0 && ts_[tsCur_].open) ctx_->End(ts_[tsCur_].disjoint.Get());  // never leave a bracket open
    for (TsFrame& f : ts_) f.open = f.pending = false;
    tsCur_ = -1;
    for (int i = 0; i < 2; ++i)
        if (selUav_[i]) {
            const UINT none[4] = {0x49742400u, 0x49742400u, 0x49742400u, 0x49742400u};  // 1e6f: no previous selection
            ctx_->ClearUnorderedAccessViewUint(selUav_[i].Get(), none);
        }
}

bool D3D11Interpolator::createNeural(std::string* error) {
    if (!csNnHidden_) {  // compiled together with the other kernels in initialize()
        if (error) *error = "nöral çekirdekler derlenmedi";
        return false;
    }
    const std::vector<float>& w = nn::refineWeights();
    // Constant buffer (b1): 921 float4 = 3684 floats.
    std::vector<float> padded(921 * 4, 0.0f);
    std::copy(w.begin(), w.end(), padded.begin());
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(padded.size() * sizeof(float));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA init{padded.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&bd, &init, &nnW_))) {
        if (error) *error = "nöral ağırlık tamponu oluşturulamadı";
        return false;
    }
    for (Tex& h : nnH_)
        if (!createTexture(width_, height_, DXGI_FORMAT_R32G32B32A32_FLOAT, true, h, error)) return false;
    return createTexture(width_, height_, DXGI_FORMAT_R8G8B8A8_UNORM, true, refined_, error);
}

void D3D11Interpolator::dispatchNeuralOutput() {
    ID3D11ShaderResourceView* srvs[8] = {nullptr, out_.srv.Get(), nullptr, nullptr,
                                         nnH_[0].srv.Get(), nnH_[1].srv.Get(), nnH_[2].srv.Get(), nnH_[3].srv.Get()};
    ID3D11UnorderedAccessView* uavs[5] = {refined_.uav.Get(), nullptr, nullptr, nullptr, statsUav_.Get()};
    ctx_->CSSetShader(csNnOutput_.Get(), nullptr, 0);
    ID3D11Buffer* cbs[] = {cb_.Get(), nnW_.Get()};
    ctx_->CSSetConstantBuffers(0, 2, cbs);
    ctx_->CSSetShaderResources(0, 8, srvs);
    ctx_->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
    ctx_->Dispatch(static_cast<UINT>(divUp(width_, 8)), static_cast<UINT>(divUp(height_, 8)), 1);
    ID3D11ShaderResourceView* nullSrv[8] = {};
    ID3D11UnorderedAccessView* nullUav[5] = {};
    ctx_->CSSetShaderResources(0, 8, nullSrv);
    ctx_->CSSetUnorderedAccessViews(0, 5, nullUav, nullptr);
}

void D3D11Interpolator::fillHud(Constants& c) const {
    const FGSettings& S = settings_;
    c.hud[0] = S.hudProtection ? S.hudStaticTau : 0.0f;
    c.hud[1] = static_cast<float>(S.hudMinNeighbours);
    c.hud[2] = S.hudRatio;
    const int n = std::clamp(S.hudRectCount, 0, FGSettings::kMaxHudRects);
    c.hud[3] = static_cast<float>(n);
    for (int i = 0; i < n; ++i) {
        c.hudRects[i * 4 + 0] = S.hudRects[i].x0;
        c.hudRects[i * 4 + 1] = S.hudRects[i].y0;
        c.hudRects[i * 4 + 2] = S.hudRects[i].x1;
        c.hudRects[i * 4 + 3] = S.hudRects[i].y1;
    }
}

void D3D11Interpolator::setConstants(const Constants& c) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx_->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memcpy(m.pData, &c, sizeof(c));
        ctx_->Unmap(cb_.Get(), 0);
    }
}

void D3D11Interpolator::dispatch(ID3D11ComputeShader* cs, std::initializer_list<ID3D11ShaderResourceView*> srvs,
                                 std::initializer_list<ID3D11UnorderedAccessView*> uavs, int groupsX, int groupsY) {
    ID3D11ShaderResourceView* srvArr[10] = {};
    ID3D11UnorderedAccessView* uavArr[4] = {};
    UINT ns = 0, nu = 0;
    for (auto* s : srvs) srvArr[ns++] = s;
    for (auto* u : uavs) uavArr[nu++] = u;
    ctx_->CSSetShader(cs, nullptr, 0);
    ID3D11Buffer* cbs[] = {cb_.Get()};
    ctx_->CSSetConstantBuffers(0, 1, cbs);
    ID3D11SamplerState* smp[] = {linear_.Get()};
    ctx_->CSSetSamplers(0, 1, smp);
    ctx_->CSSetShaderResources(0, ns, srvArr);
    ctx_->CSSetUnorderedAccessViews(0, nu, uavArr, nullptr);
    ctx_->Dispatch(static_cast<UINT>(std::max(1, groupsX)), static_cast<UINT>(std::max(1, groupsY)), 1);
    // Unbind so the next pass can use these resources with the other view type.
    ID3D11ShaderResourceView* nullSrv[10] = {};
    ID3D11UnorderedAccessView* nullUav[4] = {};
    ctx_->CSSetShaderResources(0, ns, nullSrv);
    ctx_->CSSetUnorderedAccessViews(0, nu, nullUav, nullptr);
}

void D3D11Interpolator::buildPyramid(int slot) {
    Constants c{};
    c.sizes[0] = width_;
    c.sizes[1] = height_;
    c.motion2[0] = hdr() ? 1.0f : 0.0f;  // luma pass: PQ
    setConstants(c);
    dispatch(csLuma_.Get(), {color_[slot].srv.Get()}, {luma_[slot][0].uav.Get()}, divUp(width_, 16), divUp(height_, 16));
    for (int l = 1; l < params_.levels; ++l) {
        const Tex& src = luma_[slot][l - 1];
        const Tex& dst = luma_[slot][l];
        Constants d{};
        d.sizes[0] = src.w; d.sizes[1] = src.h; d.sizes[2] = dst.w; d.sizes[3] = dst.h;
        setConstants(d);
        dispatch(csDown_.Get(), {src.srv.Get()}, {dst.uav.Get()}, divUp(dst.w, 16), divUp(dst.h, 16));
    }
}

void D3D11Interpolator::estimateFlow(int srcSlot, int dstSlot, Tex& medianOut, Tex& medianHalf,
                                     ID3D11ShaderResourceView* temporal) {
    const MotionParams& P = params_;
    for (int l = P.coarsestLevel(); l >= P.finestLevel; --l) {
        const Tex& la = luma_[srcSlot][l];
        const Tex& lb = luma_[dstSlot][l];
        Tex& f = flowLevels_[l];
        const bool hasParent = l < P.coarsestLevel();
        Constants c{};
        c.sizes[0] = la.w; c.sizes[1] = la.h;
        c.grid[0] = f.w; c.grid[1] = f.h;
        c.grid[2] = hasParent ? flowLevels_[l + 1].w : 1;
        c.grid[3] = hasParent ? flowLevels_[l + 1].h : 1;
        c.motion[0] = P.blockSize;
        c.motion[1] = hasParent ? 1 : 0;
        c.motion[2] = P.coarseRadius;
        c.motion[3] = P.refineRadius;
        c.motionF[0] = P.lambda;
        c.motionF[1] = (l == P.finestLevel) ? 1.0f : 0.0f;
        c.motionF[2] = P.neighborLambda;  // propagation: neighbour-median penalty
        c.motion2[0] = P.rescueThreshold;
        c.motion2[1] = P.rescueRadius > 0 ? static_cast<float>(std::max(P.rescueRadius, std::min(24, P.rescueCoverage >> l)))
                                          : 0.0f;
        c.motion2[2] = settings_.profileStages ? 1.0f : 0.0f;  // search: rescue counter enable
        c.motionF[3] = (temporal && l == P.finestLevel) ? 1.0f : 0.0f;
        setConstants(c);
        ID3D11ShaderResourceView* parent = hasParent ? flowLevels_[l + 1].srv.Get() : nullptr;
        dispatch(csSearch_.Get(), {la.srv.Get(), lb.srv.Get(), parent, nullptr, temporal},
                 {search_.uav.Get(), statsUav_.Get()}, divUp(f.w, 8), divUp(f.h, 8));
        if (P.light && l != P.finestLevel) {
            // Performance preset: no propagation above the finest level (same as the CPU reference).
            const D3D11_BOX box{0, 0, 0, static_cast<UINT>(f.w), static_cast<UINT>(f.h), 1};
            ctx_->CopySubresourceRegion(f.tex.Get(), 0, 0, 0, 0, search_.tex.Get(), 0, &box);
            continue;
        }
        dispatch(csPropagate_.Get(), {la.srv.Get(), lb.srv.Get(), parent, search_.srv.Get()}, {f.uav.Get()},
                 divUp(f.w, 8), divUp(f.h, 8));
    }
    const Tex& fin = flowLevels_[P.finestLevel];
    Constants c{};
    c.grid[0] = fin.w;
    c.grid[1] = fin.h;
    c.motionF[3] = temporal ? 1.0f : 0.0f;  // temporal smoothing (Phase 9)
    c.motion2[2] = P.temporalBlend;
    c.motion2[3] = P.temporalRadius;
    setConstants(c);
    dispatch(csMedian_.Get(), {fin.srv.Get(), temporal}, {medianOut.uav.Get(), medianHalf.uav.Get()}, divUp(fin.w, 8),
             divUp(fin.h, 8));
}

void D3D11Interpolator::waitIdle() {
    // Event query: returns once all previously submitted GPU work has finished.
    // Flush once, then poll without flushing: polling with flush lets some drivers put the
    // thread to sleep inside GetData, which quantizes waits to the 15.6 ms OS timer tick.
    ctx_->End(event_.Get());
    ctx_->Flush();
    BOOL done = FALSE;
    while (ctx_->GetData(event_.Get(), &done, sizeof(done), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
        std::this_thread::yield();
}

void D3D11Interpolator::timingFence(ID3D11ShaderResourceView* lastOutput) {
    if (!csFence_ || !lastOutput) return;
    dispatch(csFence_.Get(), {lastOutput}, {fenceUav_.Get()}, 1, 1);
}

void D3D11Interpolator::setTimestampTiming(bool on) {
    if (on && !ts_[0].disjoint && !createTimestamps()) on = false;
    tsOn_ = on;
}

bool D3D11Interpolator::createTimestamps() {
    if (!device_) return false;
    const D3D11_QUERY_DESC dj{D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, tq{D3D11_QUERY_TIMESTAMP, 0};
    for (TsFrame& f : ts_) {
        if (FAILED(device_->CreateQuery(&dj, &f.disjoint)) || FAILED(device_->CreateQuery(&tq, &f.motion0)) ||
            FAILED(device_->CreateQuery(&tq, &f.motion1)))
            return false;
        for (int k = 0; k < kTsInterp; ++k)
            if (FAILED(device_->CreateQuery(&tq, &f.interp0[k])) || FAILED(device_->CreateQuery(&tq, &f.interp1[k])))
                return false;
    }
    return true;
}

// Reads every finished bracket without waiting; the newest one sets motionMs / interpMs.
void D3D11Interpolator::tsCollect() {
    for (int n = 1; n <= kTsFrames; ++n) {
        TsFrame& f = ts_[(std::max(tsCur_, 0) + n) % kTsFrames];  // oldest first
        if (!f.pending) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        if (ctx_->GetData(f.disjoint.Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        f.pending = false;
        if (dj.Disjoint || dj.Frequency == 0) continue;
        auto ms = [&](ID3D11Query* a, ID3D11Query* b, double& out) {
            UINT64 t0 = 0, t1 = 0;
            if (ctx_->GetData(a, &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
                ctx_->GetData(b, &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK || t1 < t0)
                return false;
            out = static_cast<double>(t1 - t0) * 1000.0 / static_cast<double>(dj.Frequency);
            return true;
        };
        double m = 0.0;
        if (ms(f.motion0.Get(), f.motion1.Get(), m)) {
            stats_.motionMs = m;
            stats_.gpuTimes = true;
        }
        double sum = 0.0;
        int got = 0;
        for (int k = 0; k < f.interps; ++k) {
            double v = 0.0;
            if (ms(f.interp0[k].Get(), f.interp1[k].Get(), v)) { sum += v; ++got; }
        }
        if (got > 0) stats_.interpMs = sum / got;
    }
}

// Closes the previous real frame's bracket and opens one for this frame (skipped if the ring is still busy).
void D3D11Interpolator::tsBeginFrame() {
    if (tsCur_ >= 0 && ts_[tsCur_].open) {
        ctx_->End(ts_[tsCur_].disjoint.Get());
        ts_[tsCur_].open = false;
        ts_[tsCur_].pending = true;
    }
    tsCollect();
    const int next = (std::max(tsCur_, 0) + 1) % kTsFrames;
    if (ts_[next].pending) {  // GPU more than 3 frames behind: skip timing this frame instead of waiting
        tsCur_ = -1;
        return;
    }
    tsCur_ = next;
    TsFrame& f = ts_[tsCur_];
    f.interps = 0;
    f.open = true;
    ctx_->Begin(f.disjoint.Get());
}

void D3D11Interpolator::resolveStats(bool wait) {
    if (!statsPending_) return;
    D3D11_MAPPED_SUBRESOURCE m{};
    const HRESULT hr = ctx_->Map(statsStaging_.Get(), 0, D3D11_MAP_READ, wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return;  // async mode: try again next frame
    statsPending_ = false;
    if (SUCCEEDED(hr)) {
        const uint32_t* v = static_cast<const uint32_t*>(m.pData);
        const Tex& fin = flowLevels_[params_.finestLevel];
        const float total = static_cast<float>(std::max(1, fin.w * fin.h));
        stats_.meanCost = static_cast<float>(v[0]) / 1024.0f / total;
        stats_.inconsistentFraction = static_cast<float>(v[1]) / total;
        stats_.rescueFraction = v[3] ? static_cast<float>(v[2]) / static_cast<float>(v[3]) : 0.0f;
        ctx_->Unmap(statsStaging_.Get(), 0);
        stats_.sceneChange = isSceneCut(settings_, stats_.meanCost, stats_.inconsistentFraction);
    }
}

bool D3D11Interpolator::pushFrame(const ImageRGBA8& frame) {
    if (frame.width != width_ || frame.height != height_ || !device_) return false;
    if (colorFormat_ != DXGI_FORMAT_R8G8B8A8_UNORM) return false;  // CPU frames are RGBA
    Timer timer;
    newest_ ^= 1;
    ctx_->UpdateSubresource(color_[newest_].tex.Get(), 0, nullptr, frame.pixels.data(),
                            static_cast<UINT>(width_ * 4), 0);
    if (settings_.gpuTiming) waitIdle();
    stats_.uploadMs = timer.ms();
    return afterUpload();
}

bool D3D11Interpolator::pushTexture(ID3D11Texture2D* src) {
    if (!src || !device_) return false;
    D3D11_TEXTURE2D_DESC d{};
    src->GetDesc(&d);
    if (static_cast<int>(d.Width) < width_ || static_cast<int>(d.Height) < height_ || d.Format != colorFormat_)
        return false;
    Timer timer;
    newest_ ^= 1;
    // Capture textures can be larger than the content (window shrank): copy the top-left region.
    const D3D11_BOX box{0, 0, 0, static_cast<UINT>(width_), static_cast<UINT>(height_), 1};
    ctx_->CopySubresourceRegion(color_[newest_].tex.Get(), 0, 0, 0, 0, src, 0, &box);
    stats_.uploadMs = timer.ms();
    return afterUpload();
}

bool D3D11Interpolator::afterUpload() {
    // Async mode: pick up the previous pair's scene statistics if the GPU has finished them
    // (never blocks; keeps sceneChange / temporal-predictor decisions current without a sync).
    if (!settings_.gpuTiming) resolveStats(false);
    Timer timer;
    count_ = std::min(count_ + 1, 2);
    if (count_ < 2) {
        buildPyramid(newest_);
        return false;
    }
    timer.reset();
    const bool tsMode = tsOn_ && !settings_.gpuTiming;
    if (tsMode) {
        tsBeginFrame();
        if (tsCur_ >= 0) {
            timingFence(final_->srv.Get());  // previous generated frame finished: motion starts from an idle queue
            ctx_->End(ts_[tsCur_].motion0.Get());
        }
    }
    Timer stage;  // profile mode: starts with the total, so every part of motionMs lands in a stage
    const bool prof = settings_.profileStages;
    // Clear before motion so the search passes can accumulate rescue counters; consistency adds [0]/[1] later.
    const UINT zeros[4] = {0, 0, 0, 0};
    ctx_->ClearUnorderedAccessViewUint(statsUav_.Get(), zeros);
    auto lap = [&](double& slot) {
        if (!prof) return;
        waitIdle();
        slot = stage.ms();
        stage.reset();
    };
    stats_.stageMotionSetupMs = 0.0;
    lap(stats_.stageMotionSetupMs);  // stats clear + the pending upload copy, until the GPU is idle
    buildPyramid(newest_);
    lap(stats_.stagePyramidMs);
    const int prev = newest_ ^ 1;
    // Temporal predictor (same rule as the CPU backend): previous pair's flow, skipped after a cut.
    const bool temporal = hasTemporal_ && !stats_.sceneChange;
    if (temporal) {
        ctx_->CopyResource(prevF_.tex.Get(), medF_.tex.Get());
        ctx_->CopyResource(prevB_.tex.Get(), medB_.tex.Get());
    }
    estimateFlow(prev, newest_, medF_, medF16_, temporal ? prevF_.srv.Get() : nullptr);
    lap(stats_.stageFlowFwdMs);
    if (motionSummary_) {
        if (motionW_ != medF_.w || motionH_ != medF_.h) {  // first use or new size: (re)create the ring
            D3D11_TEXTURE2D_DESC d{};
            medF_.tex->GetDesc(&d);
            d.Usage = D3D11_USAGE_STAGING;
            d.BindFlags = 0;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            d.MiscFlags = 0;
            for (int k = 0; k < 3; ++k) {
                motionStaging_[k].Reset();
                motionPending_[k] = false;
                device_->CreateTexture2D(&d, nullptr, &motionStaging_[k]);
            }
            motionW_ = medF_.w;
            motionH_ = medF_.h;
        }
        // Into a slot that is not waiting to be read (the oldest pending one is overwritten if all are).
        int slot = 0;
        for (int k = 0; k < 3; ++k)
            if (!motionPending_[k] || motionSerial_[k] < motionSerial_[slot]) slot = k;
        for (int k = 0; k < 3; ++k)
            if (!motionPending_[k]) { slot = k; break; }
        if (motionStaging_[slot]) {
            ctx_->CopyResource(motionStaging_[slot].Get(), medF_.tex.Get());
            motionPending_[slot] = true;
            motionSerial_[slot] = ++motionNext_;
        }
    }
    estimateFlow(newest_, prev, medB_, medB16_, temporal ? prevB_.srv.Get() : nullptr);
    lap(stats_.stageFlowBwdMs);
    hasTemporal_ = true;

    Constants c{};
    c.grid[0] = medF_.w;
    c.grid[1] = medF_.h;
    c.motion[0] = params_.blockSize;
    c.motion2[2] = settings_.fallbackCost0;
    c.motion2[3] = settings_.fallbackCost1;
    setConstants(c);
    dispatch(csConsistency_.Get(), {medF_.srv.Get(), medB_.srv.Get()}, {statsUav_.Get(), conf_.uav.Get()},
             divUp(medF_.w, 8), divUp(medF_.h, 8));
    ctx_->CopyResource(statsStaging_.Get(), statsBuf_.Get());
    statsPending_ = true;
    lap(stats_.stageConsistencyMs);

    // Static overlay mask (Phase 7) for the interpolation pass.
    Constants sc{};
    sc.sizes[0] = width_; sc.sizes[1] = height_; sc.sizes[2] = width_; sc.sizes[3] = height_;
    sc.grid[0] = medF16_.w; sc.grid[1] = medF16_.h;
    sc.interp[1] = params_.flowScale();
    sc.interp[2] = params_.cellSize();
    fillHud(sc);
    setConstants(sc);
    dispatch(csStatic_.Get(), {nullptr, nullptr, luma_[prev][0].srv.Get(), luma_[newest_][0].srv.Get(), medF16_.srv.Get()},
             {nullptr, nullptr, static_.uav.Get()}, divUp(width_, 16), divUp(height_, 16));
    lap(stats_.stageStaticMaskMs);
    if (tsMode && tsCur_ >= 0) {
        timingFence(static_.srv.Get());  // waits for the static mask, the last motion pass
        ctx_->End(ts_[tsCur_].motion1.Get());
    }
    if (settings_.gpuTiming) {
        // The final profiled stage is already synchronized; a second event wait would only inflate the total.
        if (!prof) waitIdle();
        stats_.motionMs = timer.ms();
        stats_.gpuTimes = true;
        resolveStats();
    }
    return true;
}

bool D3D11Interpolator::interpolate(float t, ImageRGBA8* out) {
    if (count_ < 2) return false;
    t = std::clamp(t, 0.0f, 2.0f);  // (1, 2]: extrapolation (Phase 14)
    const int prev = newest_ ^ 1;

    Timer timer;
    Timer stage;  // profile mode: starts with the total, so every part of interpMs lands in a stage
    Constants c{};
    c.sizes[0] = c.sizes[2] = width_;
    c.sizes[1] = c.sizes[3] = height_;
    c.grid[0] = medF_.w;
    c.grid[1] = medF_.h;
    c.motion[0] = params_.blockSize;
    c.motion[1] = params_.light ? 1 : 0;  // interp: Performance preset uses 5 candidates
    c.interp[0] = t;
    c.interp[1] = params_.flowScale();
    c.interp[2] = params_.cellSize();
    c.interp[3] = settings_.occlusionTau;
    c.scene[0] = settings_.sceneChangeDetection ? 1.0f : 0.0f;
    c.scene[1] = settings_.sceneCostThreshold;
    c.scene[2] = settings_.sceneFractionThreshold;
    c.scene[3] = settings_.sceneHardCostThreshold;
    c.motionF[2] = settings_.sceneHardFractionThreshold;
    c.motion2[0] = settings_.fallbackStrength;
    c.motion2[1] = hdr() ? 1.0f : 0.0f;
    fillHud(c);
    setConstants(c);
    const bool prof = settings_.profileStages;
    auto lap = [&](double& slot) {
        waitIdle();
        slot = stage.ms();
        stage.reset();
    };
    stats_.stageInterpSetupMs = 0.0;
    TsFrame* tsf = (tsOn_ && !settings_.gpuTiming && tsCur_ >= 0 && ts_[tsCur_].open &&
                    ts_[tsCur_].interps < kTsInterp) ? &ts_[tsCur_] : nullptr;
    if (tsf) {
        timingFence(medF16_.srv.Get());  // motion of this pair finished before the interpolation starts
        ctx_->End(tsf->interp0[tsf->interps].Get());
    }
    // Selection state ping-pong: read the previous frame's choices (t9), write this frame's (u3).
    selWrite_ ^= 1;
    ID3D11ShaderResourceView* selRead = selSrv_[selWrite_ ^ 1].Get();
    ID3D11UnorderedAccessView* selOut = selUav_[selWrite_].Get();
    if (prof) {
        lap(stats_.stageInterpSetupMs);  // constant setup + upload until the GPU is idle
        dispatch(csCandidate_.Get(),
                 {color_[prev].srv.Get(), color_[newest_].srv.Get(), luma_[prev][0].srv.Get(),
                  luma_[newest_][0].srv.Get(), medF16_.srv.Get(), medB16_.srv.Get(), static_.srv.Get(), conf_.srv.Get(),
                  nullptr, selRead},
                 {nullptr, statsUav_.Get(), candidate_.uav.Get(), selOut}, divUp(width_, 16), divUp(height_, 16));
        lap(stats_.stageCandidateMs);
        dispatch(csSample_.Get(),
                 {color_[prev].srv.Get(), color_[newest_].srv.Get(), luma_[prev][0].srv.Get(),
                  luma_[newest_][0].srv.Get(), medF16_.srv.Get(), medB16_.srv.Get(), static_.srv.Get(), conf_.srv.Get(),
                  candidate_.srv.Get()},
                 {out_.uav.Get(), statsUav_.Get()}, divUp(width_, 16), divUp(height_, 16));
        lap(stats_.stageSampleMs);
    } else {
        // The production path remains the original single dispatch, without the profiling intermediate.
        dispatch(csInterp_.Get(),
                 {color_[prev].srv.Get(), color_[newest_].srv.Get(), luma_[prev][0].srv.Get(),
                  luma_[newest_][0].srv.Get(), medF16_.srv.Get(), medB16_.srv.Get(), static_.srv.Get(), conf_.srv.Get(),
                  nullptr, selRead},
                 {out_.uav.Get(), statsUav_.Get(), nullptr, selOut}, divUp(width_, 16), divUp(height_, 16));
    }
    final_ = &out_;
    stats_.stageNeuralMs = 0.0;
    if (refined_.tex) {
        // Neural refinement (Phase 16): hidden layer, then residual output (skipped on scene cuts).
        ctx_->CSSetConstantBuffers(1, 1, nnW_.GetAddressOf());
        dispatch(csNnHidden_.Get(), {nullptr, out_.srv.Get(), color_[prev].srv.Get(), color_[newest_].srv.Get()},
                 {nnH_[0].uav.Get(), nnH_[1].uav.Get(), nnH_[2].uav.Get(), nnH_[3].uav.Get()}, divUp(width_, 8),
                 divUp(height_, 8));
        dispatchNeuralOutput();
        if (prof) lap(stats_.stageNeuralMs);
        final_ = &refined_;
    }
    if (tsf) {
        timingFence(final_->srv.Get());  // waits for the interpolation (and neural) passes
        ctx_->End(tsf->interp1[tsf->interps++].Get());
    }
    if (settings_.gpuTiming) {
        // Candidate/sample (or neural) already ended with a sync in profile mode.
        if (!prof) waitIdle();
        stats_.interpMs = timer.ms();
    }

    stats_.readbackMs = 0.0;
    if (out) {
        Timer rb;
        if (out->width != width_ || out->height != height_) out->resize(width_, height_);
        ctx_->CopyResource(outStaging_.Get(), final_->tex.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(ctx_->Map(outStaging_.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
        const auto* src = static_cast<const uint8_t*>(m.pData);
        for (int y = 0; y < height_; ++y)
            std::memcpy(out->row(y), src + static_cast<size_t>(y) * m.RowPitch, static_cast<size_t>(width_) * 4);
        ctx_->Unmap(outStaging_.Get(), 0);
        stats_.readbackMs = rb.ms();
    }

    if (out) resolveStats();
    return true;
}

bool D3D11Interpolator::motionSummary(float& p90Px) {
    // Newest finished copy wins; older ones that are ready are discarded with it.
    int best = -1;
    for (int k = 0; k < 3; ++k) {
        if (!motionPending_[k]) continue;
        D3D11_MAPPED_SUBRESOURCE m{};
        if (ctx_->Map(motionStaging_[k].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m) != S_OK) continue;
        ctx_->Unmap(motionStaging_[k].Get(), 0);
        if (best < 0 || motionSerial_[k] > motionSerial_[best]) best = k;
    }
    if (best < 0) return false;
    for (int k = 0; k < 3; ++k)
        if (motionPending_[k] && motionSerial_[k] < motionSerial_[best]) motionPending_[k] = false;
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx_->Map(motionStaging_[best].Get(), 0, D3D11_MAP_READ, 0, &m))) return false;  // ready: no wait
    const float scale = params_.flowScale();
    motionScratch_.resize(static_cast<size_t>(motionW_) * motionH_);
    for (int y = 0; y < motionH_; ++y) {
        const float* row = reinterpret_cast<const float*>(static_cast<const uint8_t*>(m.pData) + y * m.RowPitch);
        for (int x = 0; x < motionW_; ++x)
            motionScratch_[static_cast<size_t>(y) * motionW_ + x] = std::hypot(row[x * 4], row[x * 4 + 1]) * scale;
    }
    ctx_->Unmap(motionStaging_[best].Get(), 0);
    motionPending_[best] = false;
    if (motionScratch_.empty()) return false;
    const size_t k90 = motionScratch_.size() * 9 / 10;
    std::nth_element(motionScratch_.begin(), motionScratch_.begin() + static_cast<std::ptrdiff_t>(k90), motionScratch_.end());
    p90Px = motionScratch_[k90];
    return true;
}

bool D3D11Interpolator::readFlow(FlowDebug& out) {
    if (count_ < 2) return false;
    if (!flowStaging_) {
        D3D11_TEXTURE2D_DESC d{};
        medF_.tex->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device_->CreateTexture2D(&d, nullptr, &flowStaging_))) return false;
    }
    ctx_->CopyResource(flowStaging_.Get(), medF_.tex.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx_->Map(flowStaging_.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    out.gridWidth = medF_.w;
    out.gridHeight = medF_.h;
    out.cellSize = params_.cellSize();
    out.xy.resize(static_cast<size_t>(medF_.w) * medF_.h * 2);
    const float scale = params_.flowScale();
    for (int y = 0; y < medF_.h; ++y) {
        const float* row = reinterpret_cast<const float*>(static_cast<const uint8_t*>(m.pData) + y * m.RowPitch);
        for (int x = 0; x < medF_.w; ++x) {
            const size_t i = (static_cast<size_t>(y) * medF_.w + x) * 2;
            out.xy[i] = row[x * 4] * scale;
            out.xy[i + 1] = row[x * 4 + 1] * scale;
        }
    }
    ctx_->Unmap(flowStaging_.Get(), 0);
    return true;
}

}  // namespace gfg
