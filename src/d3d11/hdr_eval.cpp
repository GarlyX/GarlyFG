// HDR quality test (Phase 13): the synthetic scenes expanded to scRGB (linear, 1.0 = 80 nits, highlights up to
// 8.0 = 640 nits) run through the FP16 path of the D3D11 backend (what live mode uses on an HDR monitor); the
// generated frames are compared with the analytic ground truth in PQ code values (perceptual, 0..1).

#include <DirectXPackedVector.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "d3d11/d3d11_interpolator.hpp"
#include "garlyfg/evaluation.hpp"

namespace gfg {

namespace {

using Microsoft::WRL::ComPtr;

float srgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

float pq(float nits) {
    const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    const float p = std::pow(std::clamp(nits / 10000.0f, 0.0f, 1.0f), m1);
    return std::pow((c1 + c2 * p) / (1.0f + c3 * p), m2);
}

// SDR frame -> scRGB with expanded highlights: lin * (1 + 7 lin^2) (white = 8.0 = 640 nits).
void toHdr(const ImageRGBA8& in, std::vector<float>& out) {
    out.resize(static_cast<size_t>(in.width) * in.height * 4);
    for (size_t i = 0; i < out.size() / 4; ++i) {
        for (int c = 0; c < 3; ++c) {
            const float l = srgbToLinear(in.pixels[i * 4 + c] / 255.0f);
            out[i * 4 + c] = l * (1.0f + 7.0f * l * l);
        }
        out[i * 4 + 3] = 1.0f;
    }
}

double pqPsnr(const std::vector<float>& a, const std::vector<float>& b) {
    double se = 0.0;
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (i % 4 == 3) continue;
        const double d = pq(std::max(0.0f, a[i]) * 80.0f) - pq(std::max(0.0f, b[i]) * 80.0f);
        se += d * d;
        ++n;
    }
    const double mse = se / static_cast<double>(std::max<size_t>(1, n));
    return mse <= 1e-14 ? 99.0 : 10.0 * std::log10(1.0 / mse);
}

}  // namespace

bool evaluateHdrCorpus(const Corpus& corpus, int stride, bool extrapolate, float sdrWhiteNits, const FGSettings& base,
                       CorpusResult& r, std::string* error) {
    r = CorpusResult{};
    stride = std::max(2, stride);
    const int n = static_cast<int>(corpus.frames.size());
    const int ahead = extrapolate ? stride : 0;
    if (n < stride + ahead + 1) return true;
    const int width = corpus.frames[0].width, height = corpus.frames[0].height;
    D3D11Interpolator fg;
    fg.setColorFormat(DXGI_FORMAT_R16G16B16A16_FLOAT);
    FGSettings s = base;
    s.backend = BackendType::D3D11;
    if (!fg.initialize(width, height, s, error)) return false;
    ID3D11Device* dev = fg.device();
    ID3D11DeviceContext* ctx = fg.context();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(width);
    td.Height = static_cast<UINT>(height);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> upload, staging;
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &upload)) || FAILED(dev->CreateTexture2D(&sd, nullptr, &staging))) {
        if (error) *error = "HDR test dokuları oluşturulamadı";
        return false;
    }
    const float white = sdrWhiteNits / 80.0f;
    auto toScRgb = [&](const ImageRGBA8& in, std::vector<float>& out) {
        out.resize(static_cast<size_t>(in.width) * in.height * 4);
        for (size_t i = 0; i < out.size() / 4; ++i) {
            for (int c = 0; c < 3; ++c) out[i * 4 + c] = srgbToLinear(in.pixels[i * 4 + c] / 255.0f) * white;
            out[i * 4 + 3] = 1.0f;
        }
    };
    std::vector<uint16_t> half(static_cast<size_t>(width) * height * 4);
    auto push = [&](const std::vector<float>& img) {
        for (size_t i = 0; i < img.size(); ++i) half[i] = DirectX::PackedVector::XMConvertFloatToHalf(img[i]);
        ctx->UpdateSubresource(upload.Get(), 0, nullptr, half.data(), static_cast<UINT>(width * 8), 0);
        fg.pushTexture(upload.Get());
    };
    std::vector<float> A, B, gt, out;
    auto readOut = [&]() {
        ctx->CopyResource(staging.Get(), fg.outputTexture());
        D3D11_MAPPED_SUBRESOURCE m{};
        out.resize(half.size());
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
        for (int y = 0; y < height; ++y) {
            const auto* row = reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(m.pData) + y * m.RowPitch);
            for (int x = 0; x < width * 4; ++x)
                out[static_cast<size_t>(y) * width * 4 + x] = DirectX::PackedVector::XMConvertHalfToFloat(row[x]);
        }
        ctx->Unmap(staging.Get(), 0);
        return true;
    };
    bool primed = false;
    for (int i = 0; i + stride + ahead < n; i += stride) {
        if (!primed) {
            toScRgb(corpus.frames[static_cast<size_t>(i)], A);
            push(A);
            primed = true;
        }
        toScRgb(corpus.frames[static_cast<size_t>(i + stride)], B);
        push(B);
        for (int k = 1; k < stride; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(stride) + (extrapolate ? 1.0f : 0.0f);
            toScRgb(corpus.frames[static_cast<size_t>(i + k + ahead)], gt);
            fg.interpolate(t, nullptr);
            if (!readOut()) {
                if (error) *error = "HDR çıktı okunamadı";
                return false;
            }
            r.psnrFG += pqPsnr(out, gt);
            r.psnrDup += pqPsnr(extrapolate || t >= 0.5f ? B : A, gt);
            ++r.samples;
        }
        A.swap(B);
    }
    if (r.samples > 0) {
        r.psnrFG /= r.samples;
        r.psnrDup /= r.samples;
    }
    return true;
}

bool evaluateHdrQuality(SceneType sceneType, int width, int height, int multiplier, int pairs, const FGSettings& base,
                        HdrQualityResult& r, std::string* error) {
    r = HdrQualityResult{};
    r.scene = sceneType;
    D3D11Interpolator fg;
    fg.setColorFormat(DXGI_FORMAT_R16G16B16A16_FLOAT);
    FGSettings s = base;
    s.backend = BackendType::D3D11;
    s.gpuTiming = true;
    if (!fg.initialize(width, height, s, error)) return false;
    ID3D11Device* dev = fg.device();
    ID3D11DeviceContext* ctx = fg.context();

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(width);
    td.Height = static_cast<UINT>(height);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> upload;
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &upload)) || FAILED(dev->CreateTexture2D(&sd, nullptr, &staging))) {
        if (error) *error = "HDR test dokuları oluşturulamadı";
        return false;
    }
    std::vector<uint16_t> half(static_cast<size_t>(width) * height * 4);
    auto push = [&](const std::vector<float>& img) {
        for (size_t i = 0; i < img.size(); ++i) half[i] = DirectX::PackedVector::XMConvertFloatToHalf(img[i]);
        ctx->UpdateSubresource(upload.Get(), 0, nullptr, half.data(), static_cast<UINT>(width * 8), 0);
        fg.pushTexture(upload.Get());
    };
    auto readOut = [&](std::vector<float>& img) {
        ctx->CopyResource(staging.Get(), fg.outputTexture());
        D3D11_MAPPED_SUBRESOURCE m{};
        img.resize(half.size());
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
        for (int y = 0; y < height; ++y) {
            const auto* row = reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(m.pData) + y * m.RowPitch);
            for (int x = 0; x < width * 4; ++x)
                img[static_cast<size_t>(y) * width * 4 + x] = DirectX::PackedVector::XMConvertHalfToFloat(row[x]);
        }
        ctx->Unmap(staging.Get(), 0);
        return true;
    };

    SyntheticScene scene(sceneType, width, height, 7);
    ImageRGBA8 sdr;
    std::vector<float> A, B, gt, out, blend;
    scene.render(0.0, sdr);
    toHdr(sdr, A);
    push(A);
    for (int i = 0; i < pairs; ++i) {
        scene.render(i + 1.0, sdr);
        toHdr(sdr, B);
        push(B);
        for (int k = 1; k < multiplier; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(multiplier);
            scene.render(i + static_cast<double>(t), sdr);
            toHdr(sdr, gt);
            fg.interpolate(t, nullptr);
            if (!readOut(out)) {
                if (error) *error = "HDR çıktı okunamadı";
                return false;
            }
            blend.resize(A.size());
            for (size_t j = 0; j < A.size(); ++j) blend[j] = A[j] + (B[j] - A[j]) * t;
            r.psnrFG += pqPsnr(out, gt);
            r.psnrBlend += pqPsnr(blend, gt);
            float peak = 0.0f;
            for (size_t j = 0; j < out.size(); ++j)
                if (j % 4 != 3) peak = std::max(peak, out[j]);
            r.peakNits = std::max(r.peakNits, static_cast<double>(peak) * 80.0);
            if (fg.stats().sceneChange) ++r.sceneCuts;
            ++r.samples;
        }
        std::swap(A, B);
    }
    if (r.samples > 0) {
        r.psnrFG /= r.samples;
        r.psnrBlend /= r.samples;
    }
    r.pairs = pairs;
    return true;
}

}  // namespace gfg
