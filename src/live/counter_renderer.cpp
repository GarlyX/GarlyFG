#include "live/counter_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gfg::live {

using Microsoft::WRL::ComPtr;

namespace {

D2D1_COLOR_F rgb(uint32_t c, float a = 1.0f) {
    return D2D1::ColorF(((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, a);
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::wstring num(const wchar_t* f, double v) {
    wchar_t b[32];
    std::swprintf(b, 32, f, v);
    return b;
}

}  // namespace

CounterRenderer::CounterRenderer() {
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));
}

float CounterRenderer::textPxFor(int overlayHeight, float scale) {
    return std::max(12.0f, overlayHeight / 1080.0f * 26.0f) * std::clamp(scale, 0.5f, 3.0f);
}

IDWriteTextFormat* CounterRenderer::format(const std::wstring& family, float size, bool bold) {
    const int size10 = static_cast<int>(std::lround(size * 10.0f));
    for (auto& f : formats_)
        if (f.size10 == size10 && f.bold == bold && f.family == family) return f.fmt.Get();
    if (formats_.size() > 24) formats_.clear();  // style changes: keep the cache small
    Format f{family, size10, bold, nullptr};
    if (!dwrite_ || FAILED(dwrite_->CreateTextFormat(family.c_str(), nullptr,
                                                     bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                                     L"tr-tr", f.fmt.GetAddressOf())))
        return nullptr;
    f.fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    formats_.push_back(f);
    return formats_.back().fmt.Get();
}

std::vector<CounterRenderer::Row> CounterRenderer::rows(const CounterStyle& st, const CounterValues& v) const {
    const unsigned it = st.items;
    const std::wstring mult = v.multiplier > 0 ? std::to_wstring(v.multiplier) + L"x" : num(L"%.2fx", v.ratio);
    std::vector<Row> out;
    if (st.list) {
        if (it & kCounterMultiplier) out.push_back({{{mult, false, 0.85f}}, L"ÇARPAN"});
        if (it & kCounterRealFps) out.push_back({{{num(L"%.0f", v.realFps), false, 0.85f}, {L" FPS", true, 0.55f}}, L"OYUN"});
        if (it & kCounterOutputFps) out.push_back({{{num(L"%.0f", v.outputFps), false, 0.85f}, {L" FPS", true, 0.55f}}, L"ÇIKIŞ"});
        if (it & kCounterLatency) out.push_back({{{num(L"%.1f", v.latencyMs), false, 0.85f}, {L" ms", true, 0.55f}}, L"GECİKME"});
        if (it & kCounterRatio) out.push_back({{{num(L"%.2fx", v.ratio), false, 0.85f}}, L"ORAN"});
        if (it & kCounterGpuTime) out.push_back({{{num(L"%.1f", v.gpuMs), false, 0.85f}, {L" ms", true, 0.55f}}, L"GPU"});
        return out;
    }
    Row main;
    if (it & kCounterMultiplier) main.spans.push_back({mult + L" ", true, 1.0f});
    const bool real = (it & kCounterRealFps) != 0, outp = (it & kCounterOutputFps) != 0;
    if (real && outp) main.spans.push_back({num(L"%.0f", v.realFps) + L" → " + num(L"%.0f", v.outputFps), false, 1.0f});
    else if (real) main.spans.push_back({num(L"%.0f", v.realFps), false, 1.0f});
    else if (outp) main.spans.push_back({num(L"%.0f", v.outputFps), false, 1.0f});
    if (real || outp) main.spans.push_back({L" FPS", true, 0.6f});
    if (!main.spans.empty()) out.push_back(main);
    std::wstring detail;
    auto add = [&](const std::wstring& s) { detail += (detail.empty() ? L"" : L"  ·  ") + s; };
    if (it & kCounterLatency) add(num(L"%.1f ms", v.latencyMs));
    if (it & kCounterRatio) add(num(L"%.2fx", v.ratio));
    if (it & kCounterGpuTime) add(L"GPU " + num(L"%.1f ms", v.gpuMs));
    if (!detail.empty()) out.push_back({{{detail, false, 0.62f}}, L""});
    return out;
}

D2D1_SIZE_F CounterRenderer::measure(const CounterStyle& st, const CounterValues& v, const float* graph, int graphCount,
                                     float textPx) {
    return layout(nullptr, st, v, graph, graphCount, textPx, 0, 0);
}

D2D1_SIZE_F CounterRenderer::draw(ID2D1RenderTarget* rt, const CounterStyle& st, const CounterValues& v,
                                  const float* graph, int graphCount, float textPx, float x, float y) {
    return layout(rt, st, v, graph, graphCount, textPx, x, y);
}

// One pass for both measuring (rt == nullptr) and drawing: the block size is known only after laying out the rows,
// so drawing first measures, paints the backdrop, then lays out again over it.
D2D1_SIZE_F CounterRenderer::layout(ID2D1RenderTarget* rt, const CounterStyle& st, const CounterValues& v,
                                    const float* graph, int graphCount, float textPx, float x, float y) {
    if (!dwrite_) return {0, 0};
    const std::wstring family = widen(st.font.empty() ? std::string("Bahnschrift") : st.font);
    const auto rs = rows(st, v);
    const bool showGraph = (st.items & kCounterGraph) && graphCount > 0;
    const float pad = st.background > 0 ? std::round(textPx * 0.45f) : std::round(textPx * 0.15f);
    const float gap = std::round(textPx * 0.18f);

    struct Placed {
        ComPtr<IDWriteTextLayout> layout;
        float x, baseline, width;
        bool accent, label;
    };
    std::vector<Placed> placed;
    float cy = pad, maxW = 0, labelW = 0;
    // List layout: labels share one column.
    if (st.list)
        for (const Row& r : rs) {
            IDWriteTextFormat* f = format(family, textPx * 0.5f, true);
            ComPtr<IDWriteTextLayout> l;
            if (f && SUCCEEDED(dwrite_->CreateTextLayout(r.label.c_str(), static_cast<UINT32>(r.label.size()), f, 4000, 1000,
                                                         l.GetAddressOf()))) {
                DWRITE_TEXT_METRICS m{};
                l->GetMetrics(&m);
                labelW = std::max(labelW, m.widthIncludingTrailingWhitespace);
            }
        }
    for (const Row& r : rs) {
        float rx = pad;
        float ascent = 0, descent = 0;
        std::vector<Placed> row;
        if (st.list) {
            IDWriteTextFormat* f = format(family, textPx * 0.5f, true);
            ComPtr<IDWriteTextLayout> l;
            if (f && SUCCEEDED(dwrite_->CreateTextLayout(r.label.c_str(), static_cast<UINT32>(r.label.size()), f, 4000, 1000,
                                                         l.GetAddressOf()))) {
                DWRITE_LINE_METRICS lm{};
                UINT32 n = 0;
                l->GetLineMetrics(&lm, 1, &n);
                row.push_back({l, rx, lm.baseline, 0, true, true});
                ascent = std::max(ascent, lm.baseline);
                descent = std::max(descent, lm.height - lm.baseline);
            }
            rx += labelW + std::round(textPx * 0.6f);
        }
        for (const Span& s : r.spans) {
            IDWriteTextFormat* f = format(family, textPx * s.sizeRel, st.bold);
            ComPtr<IDWriteTextLayout> l;
            if (!f || FAILED(dwrite_->CreateTextLayout(s.text.c_str(), static_cast<UINT32>(s.text.size()), f, 4000, 1000,
                                                       l.GetAddressOf())))
                continue;
            DWRITE_TEXT_METRICS m{};
            l->GetMetrics(&m);
            DWRITE_LINE_METRICS lm{};
            UINT32 n = 0;
            l->GetLineMetrics(&lm, 1, &n);
            row.push_back({l, rx, lm.baseline, m.widthIncludingTrailingWhitespace, s.accent, false});
            rx += m.widthIncludingTrailingWhitespace;
            ascent = std::max(ascent, lm.baseline);
            descent = std::max(descent, lm.height - lm.baseline);
        }
        // Tighter line box than the font's (fonts reserve a lot of space above digits).
        const float base = cy + ascent * 0.92f;
        for (auto& p : row) {
            p.baseline = base - p.baseline;  // top of the layout box
            placed.push_back(p);
        }
        maxW = std::max(maxW, rx - pad);
        cy += ascent * 0.92f + descent * 0.55f + gap;
    }
    if (!rs.empty()) cy -= gap;
    const float graphH = std::round(textPx * 0.9f);
    const float graphW = std::max(maxW, textPx * 5.0f);
    if (showGraph) {
        cy += rs.empty() ? 0.0f : gap * 1.5f;
        maxW = std::max(maxW, graphW);
    }
    const float graphY = cy;
    if (showGraph) cy += graphH;
    const D2D1_SIZE_F size{std::ceil(maxW + 2 * pad), std::ceil(cy + pad)};
    if (!rt) return size;

    ComPtr<ID2D1SolidColorBrush> b;
    rt->CreateSolidColorBrush(rgb(0), b.GetAddressOf());
    if (!b) return size;
    if (st.background > 0) {
        b->SetColor(rgb(0x0A0A0A, std::clamp(st.background, 0, 100) / 100.0f));
        const float r = std::round(textPx * 0.3f);
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + size.width, y + size.height), r, r), b.Get());
    }
    if (showGraph) {
        const float gx = x + pad, gy = y + graphY, gw = size.width - 2 * pad;
        const int n = std::min(graphCount, 32);
        const float bw = gw / 32.0f;
        b->SetColor(rgb(0xFFFFFF, 0.10f));
        rt->FillRectangle(D2D1::RectF(gx, gy, gx + gw, gy + graphH), b.Get());
        for (int i = 0; i < n; ++i) {
            const float h = std::clamp(graph[i], 0.0f, 1.0f);
            // 0.5 = on target: green up to 1.2x the target interval, amber up to 1.5x, red above (a hitch).
            b->SetColor(rgb(h > 0.75f ? 0xFF4D61 : (h > 0.6f ? 0xFFB02E : 0x2BD67B)));
            const float bx = gx + gw - (n - i) * bw;
            rt->FillRectangle(D2D1::RectF(bx + 0.5f, gy + graphH * (1.0f - h), bx + bw - 0.5f, gy + graphH), b.Get());
        }
        b->SetColor(rgb(0xFFFFFF, 0.45f));
        rt->FillRectangle(D2D1::RectF(gx, gy + graphH * 0.5f - 0.5f, gx + gw, gy + graphH * 0.5f + 0.5f), b.Get());
    }
    const float o = std::max(1.0f, std::round(textPx / 14.0f));
    for (const Placed& p : placed) {
        const D2D1_POINT_2F at = D2D1::Point2F(x + p.x, y + p.baseline);
        if (st.shadow) {
            b->SetColor(rgb(0x000000, 0.85f));
            const float d[8][2] = {{-o, 0}, {o, 0}, {0, -o}, {0, o}, {-o, -o}, {o, o}, {-o, o}, {o, -o}};
            for (const auto& dd : d) rt->DrawTextLayout(D2D1::Point2F(at.x + dd[0], at.y + dd[1]), p.layout.Get(), b.Get());
        }
        b->SetColor(p.accent ? rgb(st.accent) : rgb(st.color));
        rt->DrawTextLayout(at, p.layout.Get(), b.Get());
    }
    return size;
}

}  // namespace gfg::live
