#include "gui/gfx.hpp"

#include <algorithm>
#include <cmath>

namespace gfg::gui {

namespace {

D2D1_COLOR_F color(Rgb c, float a) {
    return D2D1::ColorF(((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, a);
}

D2D1_RECT_F rect(const RectF& r) { return D2D1::RectF(r.x, r.y, r.x + r.w, r.y + r.h); }

bool familyExists(IDWriteFactory* dw, const wchar_t* name) {
    ComPtr<IDWriteFontCollection> fonts;
    if (FAILED(dw->GetSystemFontCollection(&fonts, FALSE))) return false;
    UINT32 index = 0;
    BOOL exists = FALSE;
    fonts->FindFamilyName(name, &index, &exists);
    return exists != FALSE;
}

}  // namespace

RectF RectF::intersect(const RectF& o) const {
    const float l = std::max(x, o.x), t = std::max(y, o.y);
    const float r = std::min(right(), o.right()), b = std::min(bottom(), o.bottom());
    return {l, t, std::max(0.0f, r - l), std::max(0.0f, b - t)};
}

std::wstring widen(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), w.data(), n);
    return w;
}

Gfx::Gfx() {
    comInit_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));
    if (dwrite_) {
        bodyFamily_ = familyExists(dwrite_.Get(), L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
        iconFamily_ = familyExists(dwrite_.Get(), L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    }
}

Gfx::~Gfx() {
    releaseTargetResources();
    formats_.clear();
    target_.Reset();
    hwndTarget_.Reset();
    wicBitmap_.Reset();
    wic_.Reset();
    dwrite_.Reset();
    d2d_.Reset();
    if (comInit_) CoUninitialize();
}

const wchar_t* Gfx::family(Face f) const {
    switch (f) {
        case Face::Heading: return L"Bahnschrift";
        case Face::Mono: return L"Cascadia Mono";
        case Face::Icon: return iconFamily_.c_str();
        default: return bodyFamily_.c_str();
    }
}

bool Gfx::attach(HWND hwnd, float dpi) {
    hwnd_ = hwnd;
    dpi_ = dpi;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
    props.dpiX = props.dpiY = dpi;
    // Immediate present: the message loop never blocks on the vertical blank (frames are paced by the loop).
    const D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(
        hwnd, D2D1::SizeU(std::max<LONG>(1, rc.right), std::max<LONG>(1, rc.bottom)),
        D2D1_PRESENT_OPTIONS_IMMEDIATELY);
    releaseTargetResources();
    hwndTarget_.Reset();
    if (FAILED(d2d_->CreateHwndRenderTarget(props, hp, hwndTarget_.GetAddressOf()))) return false;
    target_ = hwndTarget_;
    createTargetResources();
    return true;
}

void Gfx::resize(int widthPx, int heightPx) {
    if (hwndTarget_) hwndTarget_->Resize(D2D1::SizeU(std::max(1, widthPx), std::max(1, heightPx)));
}

void Gfx::setDpi(float dpi) {
    dpi_ = dpi;
    if (target_) target_->SetDpi(dpi, dpi);
}

bool Gfx::createOffscreen(int widthDip, int heightDip, float scale) {
    if (!wic_ && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(wic_.GetAddressOf()))))
        return false;
    dpi_ = 96.0f * scale;
    const UINT w = static_cast<UINT>(std::lround(widthDip * scale)), h = static_cast<UINT>(std::lround(heightDip * scale));
    wicBitmap_.Reset();
    if (FAILED(wic_->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, wicBitmap_.GetAddressOf())))
        return false;
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi_, dpi_);
    releaseTargetResources();
    target_.Reset();
    if (FAILED(d2d_->CreateWicBitmapRenderTarget(wicBitmap_.Get(), props, target_.GetAddressOf()))) return false;
    createTargetResources();
    return true;
}

bool Gfx::savePng(const std::wstring& path) {
    if (!wic_ || !wicBitmap_) return false;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(wic_->CreateStream(stream.GetAddressOf())) ||
        FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) ||
        FAILED(wic_->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf())) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr)) || FAILED(frame->Initialize(nullptr)))
        return false;
    UINT w = 0, h = 0;
    wicBitmap_->GetSize(&w, &h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    frame->SetSize(w, h);
    frame->SetPixelFormat(&fmt);
    return SUCCEEDED(frame->WriteSource(wicBitmap_.Get(), nullptr)) && SUCCEEDED(frame->Commit()) &&
           SUCCEEDED(encoder->Commit());
}

bool Gfx::occluded() {
    return hwndTarget_ && (hwndTarget_->CheckWindowState() & D2D1_WINDOW_STATE_OCCLUDED) != 0;
}

void Gfx::createTargetResources() {
    if (!target_) return;
    target_->SetDpi(dpi_, dpi_);
    target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target_->CreateSolidColorBrush(color(0xFFFFFF, 1.0f), brush_.GetAddressOf());
}

void Gfx::releaseTargetResources() {
    brush_.Reset();
    imageBitmap_.Reset();
    imageW_ = imageH_ = 0;
}

bool Gfx::begin() {
    if (!target_ && hwnd_) attach(hwnd_, dpi_);
    if (!target_) return false;
    target_->BeginDraw();
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    return true;
}

void Gfx::end() {
    if (!target_) return;
    if (target_->EndDraw() == D2DERR_RECREATE_TARGET) {
        releaseTargetResources();
        target_.Reset();
        hwndTarget_.Reset();  // recreated by the next begin()
    }
}

ID2D1SolidColorBrush* Gfx::brush(Rgb c, float a) {
    brush_->SetColor(color(c, a));
    return brush_.Get();
}

void Gfx::clear(Rgb c) { target_->Clear(color(c, 1.0f)); }

void Gfx::fill(const RectF& r, Rgb c, float a) { target_->FillRectangle(rect(r), brush(c, a)); }

void Gfx::fillRound(const RectF& r, float radius, Rgb c, float a) {
    target_->FillRoundedRectangle(D2D1::RoundedRect(rect(r), radius, radius), brush(c, a));
}

void Gfx::strokeRound(const RectF& r, float radius, Rgb c, float width, float a) {
    const RectF in = r.inset(width * 0.5f);
    target_->DrawRoundedRectangle(D2D1::RoundedRect(rect(in), radius, radius), brush(c, a), width);
}

void Gfx::line(float x0, float y0, float x1, float y1, Rgb c, float width, float a) {
    target_->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), brush(c, a), width);
}

void Gfx::circle(float cx, float cy, float r, Rgb c, float a) {
    target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), brush(c, a));
}

void Gfx::gradientV(const RectF& r, Rgb top, float aTop, Rgb bottom, float aBottom) {
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, color(top, aTop)}, {1.0f, color(bottom, aBottom)}};
    ComPtr<ID2D1GradientStopCollection> coll;
    ComPtr<ID2D1LinearGradientBrush> lg;
    if (FAILED(target_->CreateGradientStopCollection(stops, 2, coll.GetAddressOf()))) return;
    if (FAILED(target_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(r.x, r.y), D2D1::Point2F(r.x, r.bottom())), coll.Get(),
            lg.GetAddressOf())))
        return;
    target_->FillRectangle(rect(r), lg.Get());
}

IDWriteTextFormat* Gfx::format(Face face, float size, int weight) {
    const int size10 = static_cast<int>(std::lround(size * 10.0f));
    for (auto& f : formats_)
        if (f.face == face && f.size10 == size10 && f.weight == weight) return f.fmt.Get();
    Format f{face, size10, weight, nullptr};
    if (FAILED(dwrite_->CreateTextFormat(family(face), nullptr, static_cast<DWRITE_FONT_WEIGHT>(weight),
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"tr-tr",
                                         f.fmt.GetAddressOf())))
        return nullptr;
    DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    ComPtr<IDWriteInlineObject> ellipsis;
    dwrite_->CreateEllipsisTrimmingSign(f.fmt.Get(), ellipsis.GetAddressOf());
    f.fmt->SetTrimming(&trim, ellipsis.Get());
    formats_.push_back(f);
    return formats_.back().fmt.Get();
}

void Gfx::text(std::string_view utf8, const RectF& r, const TextStyle& s) { textW(widen(utf8), r, s); }

void Gfx::textW(const std::wstring& w, const RectF& r, const TextStyle& s) {
    if (w.empty() || r.w <= 0) return;
    IDWriteTextFormat* f = format(s.face, s.size, s.weight);
    if (!f) return;
    f->SetTextAlignment(s.align == Align::Center  ? DWRITE_TEXT_ALIGNMENT_CENTER
                        : s.align == Align::Right ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                  : DWRITE_TEXT_ALIGNMENT_LEADING);
    f->SetParagraphAlignment(s.vcenter ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    f->SetWordWrapping(s.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    target_->DrawTextW(w.c_str(), static_cast<UINT32>(w.size()), f, rect(r), brush(s.color, s.alpha),
                       D2D1_DRAW_TEXT_OPTIONS_NONE);
}

float Gfx::measure(std::string_view utf8, const TextStyle& s) {
    const std::wstring w = widen(utf8);
    IDWriteTextFormat* f = format(s.face, s.size, s.weight);
    if (!f || w.empty()) return 0.0f;
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_->CreateTextLayout(w.c_str(), static_cast<UINT32>(w.size()), f, 10000.0f, 1000.0f,
                                         layout.GetAddressOf())))
        return 0.0f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}

float Gfx::measureHeight(std::string_view utf8, float width, const TextStyle& s) {
    const std::wstring w = widen(utf8);
    IDWriteTextFormat* f = format(s.face, s.size, s.weight);
    if (!f || w.empty()) return 0.0f;
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_->CreateTextLayout(w.c_str(), static_cast<UINT32>(w.size()), f, std::max(1.0f, width), 10000.0f,
                                         layout.GetAddressOf())))
        return 0.0f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return m.height;
}

void Gfx::icon(wchar_t glyph, const RectF& r, float size, Rgb c, float a) {
    TextStyle s;
    s.face = Face::Icon;
    s.size = size;
    s.color = c;
    s.alpha = a;
    s.align = Align::Center;
    textW(std::wstring(1, glyph), r, s);
}

void Gfx::image(const ImageRGBA8& img, const RectF& dst) {
    if (img.empty()) return;
    if (!imageBitmap_ || imageW_ != img.width || imageH_ != img.height) {
        imageBitmap_.Reset();
        const D2D1_BITMAP_PROPERTIES bp =
            D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        if (FAILED(target_->CreateBitmap(D2D1::SizeU(img.width, img.height), bp, imageBitmap_.GetAddressOf()))) return;
        imageW_ = img.width;
        imageH_ = img.height;
    }
    swizzle_.resize(img.pixels.size());
    for (size_t i = 0; i + 3 < img.pixels.size(); i += 4) {
        swizzle_[i] = img.pixels[i + 2];
        swizzle_[i + 1] = img.pixels[i + 1];
        swizzle_[i + 2] = img.pixels[i];
        swizzle_[i + 3] = 255;
    }
    imageBitmap_->CopyFromMemory(nullptr, swizzle_.data(), static_cast<UINT32>(img.width * 4));
    target_->DrawBitmap(imageBitmap_.Get(), rect(dst), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void Gfx::chart(const std::vector<float>& values, int capacity, const RectF& area, float maxValue, Rgb c, float width,
                bool fillArea) {
    if (values.size() < 2 || maxValue <= 0.0f) return;
    const int cap = std::max(capacity, static_cast<int>(values.size()));
    const float step = area.w / static_cast<float>(cap - 1);
    const float x0 = area.right() - step * static_cast<float>(values.size() - 1);
    auto yOf = [&](float v) { return area.bottom() - std::clamp(v / maxValue, 0.0f, 1.0f) * area.h; };
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(d2d_->CreatePathGeometry(path.GetAddressOf())) || FAILED(path->Open(sink.GetAddressOf()))) return;
    sink->BeginFigure(D2D1::Point2F(x0, yOf(values[0])), D2D1_FIGURE_BEGIN_HOLLOW);
    for (size_t i = 1; i < values.size(); ++i) sink->AddLine(D2D1::Point2F(x0 + step * i, yOf(values[i])));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    if (fillArea) {
        ComPtr<ID2D1PathGeometry> areaPath;
        ComPtr<ID2D1GeometrySink> as;
        if (SUCCEEDED(d2d_->CreatePathGeometry(areaPath.GetAddressOf())) && SUCCEEDED(areaPath->Open(as.GetAddressOf()))) {
            as->BeginFigure(D2D1::Point2F(x0, area.bottom()), D2D1_FIGURE_BEGIN_FILLED);
            for (size_t i = 0; i < values.size(); ++i) as->AddLine(D2D1::Point2F(x0 + step * i, yOf(values[i])));
            as->AddLine(D2D1::Point2F(area.right(), area.bottom()));
            as->EndFigure(D2D1_FIGURE_END_CLOSED);
            as->Close();
            const D2D1_GRADIENT_STOP stops[2] = {{0.0f, color(c, 0.35f)}, {1.0f, color(c, 0.0f)}};
            ComPtr<ID2D1GradientStopCollection> coll;
            ComPtr<ID2D1LinearGradientBrush> lg;
            if (SUCCEEDED(target_->CreateGradientStopCollection(stops, 2, coll.GetAddressOf())) &&
                SUCCEEDED(target_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, area.y), D2D1::Point2F(0, area.bottom())),
                    coll.Get(), lg.GetAddressOf())))
                target_->FillGeometry(areaPath.Get(), lg.Get());
        }
    }
    target_->DrawGeometry(path.Get(), brush(c, 1.0f), width);
}

void Gfx::pushClip(const RectF& r) { target_->PushAxisAlignedClip(rect(r), D2D1_ANTIALIAS_MODE_ALIASED); }

void Gfx::popClip() { target_->PopAxisAlignedClip(); }

}  // namespace gfg::gui
