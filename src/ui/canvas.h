// Direct2D and DirectWrite drawing into memory. Uses the software renderer on purpose: our windows are simple, and it
// avoids the tens of megabytes a graphics-card device costs in every program.
#pragma once
#include "core/win.h"
#include <d2d1_1.h>
#include <dwrite_2.h>
#include <wrl/client.h>
#include <map>
#include <unordered_map>
namespace wc::ui {
using Microsoft::WRL::ComPtr;
struct Color { float r = 0, g = 0, b = 0, a = 1; bool operator==(const Color&) const = default; };
constexpr Color rgb(uint32_t v, float a = 1) { return {((v >> 16) & 255) / 255.f, ((v >> 8) & 255) / 255.f, (v & 255) / 255.f, a}; }
constexpr Color mix(Color a, Color b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}; }
constexpr float brightness(Color c) { return .299f * c.r + .587f * c.g + .114f * c.b; }
COLORREF ref(Color c);

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    Rect inset(float dx, float dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};
enum class Align { Left, Center, Right };
struct Font {
    float size = 12; int weight = 400; Align align = Align::Left; std::wstring family; bool wrap = false; bool top = false;
    bool operator<(const Font& o) const { return std::tie(size, weight, align, family, wrap, top) < std::tie(o.size, o.weight, o.align, o.family, o.wrap, o.top); }
};

// Draws in units of 1/96 inch; scale turns them into pixels.
class Canvas {
public:
    void begin(int widthPx, int heightPx, float scale, Color clear);      // a transparent clear colour keeps alpha
    void beginOn(HDC dc, const RECT& px, float scale);                    // draws over what is there
    void end();
    void copyTo(HDC dc, int x = 0, int y = 0) const;
    void showLayered(HWND window, POINT at, BYTE opacity = 255) const;    // per-pixel transparency
    HDC dc() const { return mem_; }
    float width() const { return w_ / scale_; }
    float height() const { return h_ / scale_; }

    void fill(const Rect& r, Color c, float radius = 0);
    void gradient(const Rect& r, Color top, Color bottom, float radius = 0, bool horizontal = false);
    void frame(const Rect& r, Color c, float thickness = 1, float radius = 0);
    void line(float x1, float y1, float x2, float y2, Color c, float thickness = 1);
    void area(const std::vector<D2D1_POINT_2F>& top, float bottom, Color fill, Color edge);   // chart
    void text(std::wstring_view s, const Rect& r, const Font& f, Color c);
    float measure(std::wstring_view s, const Font& f);
    float measureHeight(std::wstring_view s, const Font& f, float width);
    void glyph(wchar_t code, const Rect& r, float size, Color c);         // Windows' own icon font
    void icon(HICON i, const Rect& r, float opacity = 1);
    void bitmap(HBITMAP b, const Rect& r);
    void forget(HICON i) { icons_.erase(i); }
    void forgetIcons() { icons_.clear(); }
    void clip(const Rect& r);
    void unclip();

    Canvas() = default;
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    ~Canvas();
private:
    ComPtr<ID2D1DCRenderTarget> rt_; ComPtr<ID2D1SolidColorBrush> brush_;
    std::unordered_map<HICON, ComPtr<ID2D1Bitmap>> icons_;
    HDC mem_ = nullptr; HBITMAP dib_ = nullptr; HGDIOBJ old_ = nullptr; int w_ = 0, h_ = 0, dibW_ = 0, dibH_ = 0; float scale_ = 1; bool drawing_ = false;
    bool target();
    ID2D1SolidColorBrush* brush(Color c);
    IDWriteTextFormat* format(const Font& f);
};
void releaseDrawing();   // frees the shared factories at exit, so leak checks stay clean
}
