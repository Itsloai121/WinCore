#include "canvas.h"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
namespace wc::ui {
namespace {
struct Shared { ComPtr<ID2D1Factory> d2d; ComPtr<IDWriteFactory> write; ComPtr<IWICImagingFactory> wic; std::map<Font, ComPtr<IDWriteTextFormat>> fonts; std::wstring text, symbols; } g;
bool hasFont(const wchar_t* n) {
    ComPtr<IDWriteFontCollection> c; UINT32 i; BOOL found = FALSE;
    return g.write && SUCCEEDED(g.write->GetSystemFontCollection(&c)) && SUCCEEDED(c->FindFamilyName(n, &i, &found)) && found;
}
void prepare() {
    if (g.d2d) return;
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, g.d2d.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(g.write.GetAddressOf()));
    g.text = hasFont(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    g.symbols = hasFont(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
}
D2D1_RECT_F rf(const Rect& r) { return {r.x, r.y, r.x + r.w, r.y + r.h}; }
D2D1_COLOR_F cf(Color c) { return {c.r, c.g, c.b, c.a}; }
}
void releaseDrawing() { g = {}; }
COLORREF ref(Color c) { auto b = [](float v) { return (BYTE)std::lround(std::clamp(v, 0.f, 1.f) * 255); }; return RGB(b(c.r), b(c.g), b(c.b)); }

Canvas::~Canvas() { if (mem_) { SelectObject(mem_, old_); DeleteObject(dib_); DeleteDC(mem_); } }
bool Canvas::target() {
    prepare();
    if (rt_) return true;
    auto p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    return g.d2d && SUCCEEDED(g.d2d->CreateDCRenderTarget(&p, &rt_)) && SUCCEEDED(rt_->CreateSolidColorBrush(D2D1::ColorF(0), &brush_));
}
void Canvas::begin(int w, int h, float scale, Color clear) {
    w_ = std::max(w, 1); h_ = std::max(h, 1); scale_ = scale;
    if (!mem_) { mem_ = CreateCompatibleDC(nullptr); old_ = nullptr; }
    if (!dib_ || w_ > dibW_ || h_ > dibH_ || w_ * h_ * 4 < dibW_ * dibH_) {
        BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w_, -h_, 1, 32, BI_RGB, 0, 0, 0, 0, 0}; void* bits;
        HBITMAP d = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!d) return;
        HGDIOBJ prev = SelectObject(mem_, d);
        if (!old_) old_ = prev; else DeleteObject(dib_);
        dib_ = d; dibW_ = w_; dibH_ = h_;
    }
    if (!target()) return;
    RECT r{0, 0, w_, h_};
    if (FAILED(rt_->BindDC(mem_, &r))) return;
    rt_->SetDpi(96 * scale, 96 * scale);
    rt_->BeginDraw(); drawing_ = true;
    rt_->Clear(cf({clear.r * 1, clear.g, clear.b, clear.a}));
    rt_->SetTextAntialiasMode(clear.a < 1 ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE : D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
}
void Canvas::beginOn(HDC dc, const RECT& px, float scale) {
    if (!target() || IsRectEmpty(&px)) return;
    w_ = px.right - px.left; h_ = px.bottom - px.top; scale_ = scale;
    if (FAILED(rt_->BindDC(dc, &px))) return;
    rt_->SetDpi(96 * scale, 96 * scale); rt_->BeginDraw(); drawing_ = true;
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
}
void Canvas::end() {
    if (!drawing_) return;
    drawing_ = false;
    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) { rt_.Reset(); brush_.Reset(); icons_.clear(); }
}
void Canvas::copyTo(HDC dc, int x, int y) const { BitBlt(dc, x, y, w_, h_, mem_, 0, 0, SRCCOPY); }
void Canvas::showLayered(HWND w, POINT at, BYTE opacity) const {
    SIZE s{w_, h_}; POINT src{}; BLENDFUNCTION b{AC_SRC_OVER, 0, opacity, AC_SRC_ALPHA};
    UpdateLayeredWindow(w, nullptr, &at, &s, mem_, &src, 0, &b, ULW_ALPHA);
}
ID2D1SolidColorBrush* Canvas::brush(Color c) { brush_->SetColor(cf(c)); return brush_.Get(); }
void Canvas::fill(const Rect& r, Color c, float rad) {
    if (!drawing_ || r.w <= 0 || r.h <= 0) return;
    if (rad > 0) rt_->FillRoundedRectangle({rf(r), rad, rad}, brush(c)); else rt_->FillRectangle(rf(r), brush(c));
}
void Canvas::gradient(const Rect& r, Color a, Color b, float rad, bool horizontal) {
    if (!drawing_) return;
    D2D1_GRADIENT_STOP s[] = {{0, cf(a)}, {1, cf(b)}}; ComPtr<ID2D1GradientStopCollection> c; ComPtr<ID2D1LinearGradientBrush> br;
    if (FAILED(rt_->CreateGradientStopCollection(s, 2, &c)) ||
        FAILED(rt_->CreateLinearGradientBrush({{r.x, r.y}, {horizontal ? r.right() : r.x, horizontal ? r.y : r.bottom()}}, c.Get(), &br))) return;
    if (rad > 0) rt_->FillRoundedRectangle({rf(r), rad, rad}, br.Get()); else rt_->FillRectangle(rf(r), br.Get());
}
void Canvas::frame(const Rect& r, Color c, float t, float rad) {
    if (!drawing_) return;
    auto q = rf(r.inset(t / 2, t / 2));
    if (rad > 0) rt_->DrawRoundedRectangle({q, rad, rad}, brush(c), t); else rt_->DrawRectangle(q, brush(c), t);
}
void Canvas::line(float x1, float y1, float x2, float y2, Color c, float t) { if (drawing_) rt_->DrawLine({x1, y1}, {x2, y2}, brush(c), t); }
void Canvas::area(const std::vector<D2D1_POINT_2F>& p, float bottom, Color fillColor, Color edge) {
    if (!drawing_ || p.size() < 2) return;
    ComPtr<ID2D1PathGeometry> shape; ComPtr<ID2D1GeometrySink> s;
    if (FAILED(g.d2d->CreatePathGeometry(&shape)) || FAILED(shape->Open(&s))) return;
    s->BeginFigure({p.front().x, bottom}, D2D1_FIGURE_BEGIN_FILLED); s->AddLines(p.data(), (UINT32)p.size()); s->AddLine({p.back().x, bottom});
    s->EndFigure(D2D1_FIGURE_END_CLOSED); s->Close();
    rt_->FillGeometry(shape.Get(), brush(fillColor));
    for (size_t i = 1; i < p.size(); ++i) rt_->DrawLine(p[i - 1], p[i], brush(edge), 1.5f);
}
IDWriteTextFormat* Canvas::format(const Font& f) {
    prepare();
    auto& slot = g.fonts[f];
    if (!slot && g.write) {
        auto& family = f.family.empty() ? g.text : f.family;
        g.write->CreateTextFormat(family.c_str(), nullptr, (DWRITE_FONT_WEIGHT)f.weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, f.size, L"", &slot);
        if (!slot) return nullptr;
        slot->SetTextAlignment(f.align == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER : f.align == Align::Right ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
        slot->SetParagraphAlignment(f.top ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        slot->SetWordWrapping(f.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING t{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0}; ComPtr<IDWriteInlineObject> dots;
        if (!f.wrap && SUCCEEDED(g.write->CreateEllipsisTrimmingSign(slot.Get(), &dots))) slot->SetTrimming(&t, dots.Get());
    }
    return slot.Get();
}
void Canvas::text(std::wstring_view s, const Rect& r, const Font& f, Color c) {
    if (!drawing_ || s.empty() || r.w <= 0) return;
    if (auto* t = format(f)) rt_->DrawText(s.data(), (UINT32)s.size(), t, rf(r), brush(c), (D2D1_DRAW_TEXT_OPTIONS)(D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT));
}
static DWRITE_TEXT_METRICS metrics(IDWriteTextFormat* t, std::wstring_view s, float w) {
    DWRITE_TEXT_METRICS m{}; ComPtr<IDWriteTextLayout> l;
    if (t && SUCCEEDED(g.write->CreateTextLayout(s.data(), (UINT32)s.size(), t, w, 10000, &l))) l->GetMetrics(&m);
    return m;
}
float Canvas::measure(std::wstring_view s, const Font& f) { Font left = f; left.align = Align::Left; left.wrap = false; return std::ceil(metrics(format(left), s, 10000).widthIncludingTrailingWhitespace); }
float Canvas::measureHeight(std::wstring_view s, const Font& f, float w) { return std::ceil(metrics(format(f), s, w).height); }
void Canvas::glyph(wchar_t code, const Rect& r, float size, Color c) { prepare(); Font f; f.size = size; f.align = Align::Center; f.family = g.symbols; text({&code, 1}, r, f, c); }
void Canvas::icon(HICON i, const Rect& r, float opacity) {
    if (!drawing_ || !i) return;
    auto& b = icons_[i];
    if (!b) {
        if (!g.wic) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g.wic));
        ComPtr<IWICBitmap> w; ComPtr<IWICFormatConverter> f;
        if (g.wic && SUCCEEDED(g.wic->CreateBitmapFromHICON(i, &w)) && SUCCEEDED(g.wic->CreateFormatConverter(&f)) &&
            SUCCEEDED(f->Initialize(w.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) rt_->CreateBitmapFromWicBitmap(f.Get(), nullptr, &b);
    }
    if (b) rt_->DrawBitmap(b.Get(), rf(r), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}
void Canvas::bitmap(HBITMAP h, const Rect& r) {
    if (!drawing_ || !h) return;
    if (!g.wic) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g.wic));
    ComPtr<IWICBitmap> w; ComPtr<IWICFormatConverter> f; ComPtr<ID2D1Bitmap> b;
    if (!g.wic || FAILED(g.wic->CreateBitmapFromHBITMAP(h, nullptr, WICBitmapUsePremultipliedAlpha, &w)) || FAILED(g.wic->CreateFormatConverter(&f)) ||
        FAILED(f->Initialize(w.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) || FAILED(rt_->CreateBitmapFromWicBitmap(f.Get(), nullptr, &b))) return;
    auto s = b->GetSize(); float k = std::min({r.w / s.width, r.h / s.height, 1.f}), w2 = s.width * k, h2 = s.height * k;
    rt_->DrawBitmap(b.Get(), rf({r.x + (r.w - w2) / 2, r.y + (r.h - h2) / 2, w2, h2}));
}
void Canvas::clip(const Rect& r) { if (drawing_) rt_->PushAxisAlignedClip(rf(r), D2D1_ANTIALIAS_MODE_ALIASED); }
void Canvas::unclip() { if (drawing_) rt_->PopAxisAlignedClip(); }
}
