// Bar: an optional taskbar next to the one of Windows, which keeps running untouched.
//   wincore-bar [--pin]
// It asks Windows for its strip of the screen and gives it back when it closes, also after a crash.
#include "core/fs.h"
#include "core/journal.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/bar/layout.h"
#include "engine/bar/screen.h"
#include "engine/bar/status.h"
#include "engine/bar/tasks.h"
#include "engine/bar/theme.h"
#include "engine/monitor/monitor.h"
#include "ui/icons.h"
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <algorithm>
#include <unordered_set>
using namespace wc;
using ui::Rect;

enum class Part { None, Button, Task, More, Widget };
struct Spot { Part part = Part::None; size_t index = 0; bool operator==(const Spot&) const = default; };

// Everything the bars of all monitors share.
struct Shared {
    Config config; bar::Theme theme; bar::Tasks tasks; std::vector<bar::AppWindow> windows; HWND active = nullptr; std::unordered_set<HWND> calling;   // calling: windows that want attention
    std::vector<std::wstring> pinned, widgets, buttons; monitor::Totals now; bar::Battery battery; std::unique_ptr<bar::Volume> volume; std::unique_ptr<ui::Icons> icons; bool pin = false; int busy = 0;   // busy: a menu or question of a bar is open, so no bar may be replaced now
    struct Busy { int& n; explicit Busy(int& x) : n(x) { ++n; } ~Busy() { --n; } };
    std::unordered_map<std::wstring, std::wstring> names; const std::wstring& nameOfApp(const std::wstring& app) { auto [i, fresh] = names.try_emplace(app); if (fresh) i->second = bar::appName(app); return i->second; }
};
static HWND gBars[16]{};   // for the crash handler, which must not touch anything complicated
static ui::Color color(uint32_t v, float a = 1) { return ui::rgb(v, a); }
static void start(HWND owner, const wchar_t* program, const std::vector<std::wstring>& args = {}) { if (auto r = runProgram(join(exeFolder(), program), args); !r) ui::tell(owner, L"This part of WinCore did not start", r.error().text(), true); }

class Calendar : public ui::Window {
public:
    void open(const RECT& near_, HWND owner) {
        if (!createAt(L"Calendar", WS_POPUP | WS_BORDER, WS_EX_TOOLWINDOW | WS_EX_TOPMOST, {near_.left, near_.top, near_.left + 10, near_.top + 10}, owner)) return;
        HWND m = CreateWindowExW(0, MONTHCAL_CLASSW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10, h_, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (colors_.dark) { SetWindowTheme(m, L"", L""); /* the themed calendar ignores colours */ MonthCal_SetColor(m, MCSC_BACKGROUND, ui::ref(colors_.window)); MonthCal_SetColor(m, MCSC_MONTHBK, ui::ref(colors_.window)); MonthCal_SetColor(m, MCSC_TEXT, ui::ref(colors_.text)); MonthCal_SetColor(m, MCSC_TITLEBK, ui::ref(colors_.panel)); MonthCal_SetColor(m, MCSC_TITLETEXT, ui::ref(colors_.text)); MonthCal_SetColor(m, MCSC_TRAILINGTEXT, ui::ref(colors_.dim)); }
        NONCLIENTMETRICSW n{sizeof n}; SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof n, &n, 0, GetDpiForWindow(h_)); font_ = CreateFontIndirectW(&n.lfMessageFont); SendMessageW(m, WM_SETFONT, (WPARAM)font_, FALSE);
        RECT r{}; MonthCal_GetMinReqRect(m, &r); int w = r.right + px(12), h = r.bottom + px(12); MoveWindow(m, px(5), px(5), r.right, r.bottom, FALSE);
        MONITORINFO i{sizeof i}; GetMonitorInfoW(MonitorFromRect(&near_, MONITOR_DEFAULTTONEAREST), &i); int x = std::clamp((int)near_.right - w, (int)i.rcWork.left + 4, (int)i.rcWork.right - w - 4), y = std::clamp((int)near_.bottom + 4, (int)i.rcWork.top + 4, (int)i.rcWork.bottom - h - 4);
        SetWindowPos(h_, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW); SetForegroundWindow(h_); SetFocus(m);
    }
    ~Calendar() override { if (font_) DeleteObject(font_); }
private:
    HFONT font_ = nullptr;
    bool key(UINT vk) override { if (vk == VK_ESCAPE) { PostMessageW(h_, WM_CLOSE, 0, 0); return true; } return false; }
    LRESULT handle(UINT m, WPARAM w, LPARAM l) override { if (m == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) { PostMessageW(h_, WM_CLOSE, 0, 0); return 0; } return Window::handle(m, w, l); }
};

class BarWindow : public ui::Window {
    Shared& s_; bar::Monitor monitor_; bool reserved_ = false, covered_ = false, tracking_ = false, shown_ = false; RECT at_{}; bar::Places places_; std::vector<bar::Group> groups_; Spot hover_, down_; HWND tip_ = nullptr; std::wstring tipText_; std::unique_ptr<Calendar> calendar_;
public:
    BarWindow(Shared& s, const bar::Monitor& m) : s_(s), monitor_(m) {}
    ~BarWindow() override { if (!h_) return; for (auto& b : gBars) if (b == h_) b = nullptr; if (reserved_) bar::release(h_); DestroyWindow(h_); }
    bool open() {
        auto r = bar::stripAt(monitor_.area, edge(), 10); if (!createAt(L"WinCore bar", WS_POPUP, WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED, r, nullptr)) return false;
        tip_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, 0, 0, 0, 0, h_, nullptr, GetModuleHandleW(nullptr), nullptr); TTTOOLINFOW t{sizeof t}; t.uFlags = TTF_IDISHWND | TTF_SUBCLASS; t.hwnd = h_; t.uId = (UINT_PTR)h_; t.lpszText = LPSTR_TEXTCALLBACKW; SendMessageW(tip_, TTM_ADDTOOLW, 0, (LPARAM)&t); SendMessageW(tip_, TTM_SETMAXTIPWIDTH, 0, 500);
        for (auto& b : gBars) if (!b) { b = h_; break; }
        claim(); return true;
    }
    void claim() { reserved_ = bar::reserve(h_); settle(); }   // also after Explorer was restarted
    void settle() {
        at_ = bar::settle(h_, monitor_.area, edge(), px((float)s_.config.num(L"bar.size")), reserved_);
        SetWindowPos(h_, covered_ ? HWND_BOTTOM : HWND_TOPMOST, at_.left, at_.top, at_.right - at_.left, at_.bottom - at_.top, SWP_NOACTIVATE); draw();
        if (!shown_) { shown_ = true; ShowWindow(h_, SW_SHOWNOACTIVATE); }
    }
    void draw() {
        int w = at_.right - at_.left, h = at_.bottom - at_.top; if (!h_ || w <= 0 || h <= 0) return;
        canvas_.begin(w, h, scale_, {0, 0, 0, 0}); arrange(); picture(canvas_); canvas_.end(); canvas_.showLayered(h_, {at_.left, at_.top});
    }
    const bar::Monitor& monitor() const { return monitor_; }
    void forgetIcons() { canvas_.forgetIcons(); }
private:
    bar::Edge edge() const { return bar::edgeOf(s_.config.str(L"bar.edge")); }
    bool vertical() const { return edge() == bar::Edge::Left || edge() == bar::Edge::Right; }
    float thickness() const { return (float)s_.config.num(L"bar.size"); }
    float iconSize() const { return std::min((float)s_.config.num(L"bar.iconSize"), thickness() - 8); }
    bool labels() const { return s_.config.on(L"bar.labels") && (!vertical() || thickness() >= 80); }
    ui::Font font(float size = 0, int weight = 400, ui::Align a = ui::Align::Left) const { ui::Font f; f.size = size ? size : (float)s_.theme.fontSize; f.weight = weight; f.align = a; f.family = s_.theme.font; return f; }

    // ------------------------------------------------------------ where things go
    struct View { std::wstring big, less; wchar_t glyph = 0; bool warn = false; };   // what a widget shows
    View view(const std::wstring& w) const {
        auto& n = s_.now; if (w == L"cpu") return {std::format(L"{:.0f}%", n.cpu), L"CPU", 0, n.cpu > 90};
        if (w == L"memory") { double m = n.memoryTotal ? 100.0 * (double)n.memoryUsed / (double)n.memoryTotal : 0; return {std::format(L"{:.0f}%", m), L"RAM", 0, m > 92}; }
        if (w == L"volume") { int v = s_.volume && s_.volume->available() ? s_.volume->percent() : -1; if (v < 0) return {}; bool m = s_.volume->muted(); return {m ? L"off" : std::to_wstring(v) + L"%", {}, (wchar_t)(m ? 0xE74F : v == 0 ? 0xE992 : v < 34 ? 0xE993 : v < 67 ? 0xE994 : 0xE995)}; }
        if (w == L"battery") { auto& b = s_.battery; if (!b.present) return {}; return {std::to_wstring(b.percent) + L"%", {}, (wchar_t)(b.charging ? 0xE945 : b.percent >= 100 ? 0xE83F : 0xE850 + b.percent / 10), b.percent < 15 && !b.charging}; }
        if (w == L"clock") return {bar::clockText(s_.config.on(L"bar.clockSeconds")), bar::dateText(false)};
        return {};
    }
    void arrange() {
        std::vector<bar::AppWindow> mine; bool all = bars() == 1; for (auto& w : s_.windows) if (all || w.monitor == monitor_.handle) mine.push_back(w);
        groups_ = bar::group(s_.pinned, mine, !labels());
        bar::Wants w; w.width = canvas_.width(); w.height = canvas_.height(); w.vertical = vertical(); w.centered = s_.config.on(L"bar.centered"); float cell = std::max(iconSize() + 16, vertical() ? 36.f : 30.f);
        for (auto& b : s_.buttons) w.buttons.push_back(b == L"start" && !s_.theme.start.empty() && !vertical() ? canvas_.measure(s_.theme.start, font(0, 600)) + 44 : cell);
        bool two = thickness() >= 36;
        for (auto& n : s_.widgets) {
            auto v = view(n); if (v.big.empty()) { w.widgets.push_back(0); continue; }
            if (vertical()) w.widgets.push_back(v.glyph || !v.less.empty() ? 38.f : 24.f);
            else if (n == L"clock") w.widgets.push_back(std::ceil(std::max(canvas_.measure(v.big, font()), two ? canvas_.measure(v.less, font(10.5f)) : 0)) + 14);
            else w.widgets.push_back(v.glyph ? 34 + canvas_.measure(L"100%", font()) : two ? 46 : canvas_.measure(v.less + L" 100%", font()) + 12);
        }
        w.tasks = (int)groups_.size(); w.taskMin = labels() && !vertical() ? iconSize() + 36 : cell; w.taskMax = labels() && !vertical() ? 180.f : cell; places_ = bar::arrange(w);
        for (size_t i = 0; i < places_.widgets.size(); ++i) if (w.widgets[i] == 0) places_.widgets[i] = {};
    }
    static int bars() { int n = 0; for (auto b : gBars) n += b != nullptr; return n; }
    static Rect rect(const bar::Box& b) { return {b.x, b.y, b.w, b.h}; }
    Spot spotAt(float x, float y) const {
        auto find = [&](const std::vector<bar::Box>& v, Part p) -> Spot { for (size_t i = 0; i < v.size(); ++i) if (!v[i].empty() && rect(v[i]).contains(x, y)) return {p, i}; return {}; };
        if (auto s = find(places_.buttons, Part::Button); s.part != Part::None) return s; if (auto s = find(places_.tasks, Part::Task); s.part != Part::None) return s; if (!places_.more.empty() && rect(places_.more).contains(x, y)) return {Part::More, 0}; return find(places_.widgets, Part::Widget);
    }

    // ------------------------------------------------------------ look
    void bevel(ui::Canvas& c, const Rect& r, bool sunken) const { auto light = color(0xFFFFFF), dark = color(0x404040), grey = color(s_.theme.line); auto a = sunken ? dark : light, b = sunken ? light : dark; c.line(r.x + .5f, r.y + .5f, r.right() - .5f, r.y + .5f, a); c.line(r.x + .5f, r.y + .5f, r.x + .5f, r.bottom() - .5f, a); c.line(r.x + .5f, r.bottom() - .5f, r.right() - .5f, r.bottom() - .5f, b); c.line(r.right() - .5f, r.y + .5f, r.right() - .5f, r.bottom() - .5f, b); if (!sunken) { c.line(r.x + 1.5f, r.bottom() - 1.5f, r.right() - 1.5f, r.bottom() - 1.5f, grey); c.line(r.right() - 1.5f, r.y + 1.5f, r.right() - 1.5f, r.bottom() - 1.5f, grey); } }
    void back(ui::Canvas& c, const Rect& r, bool hot, bool on, bool running) const {
        auto& t = s_.theme; if (t.shape == L"bevel") { if (hot || on) c.fill(r, color(on ? t.active : t.hover)); if (running || on || hot) bevel(c, r, on); return; }
        float rad = t.shape == L"square" ? 0.f : t.shape == L"glass" ? 4.f : 6.f;
        if (t.shape == L"glass" && (running || hot)) { c.gradient(r, color(on || hot ? t.hover : t.active, on ? .95f : .7f), color(t.active, on ? .8f : .35f), rad); c.frame(r, color(t.line, on || hot ? .9f : .45f), 1, rad); return; }
        if (on || hot) c.fill(r, color(on ? t.active : t.hover, on && hot ? .9f : 1), rad);
    }
    void picture(ui::Canvas& c) {
        auto& t = s_.theme; float w = c.width(), h = c.height(), a = (float)t.opacity / 100; Rect all{0, 0, w, h}; c.gradient(all, color(t.top, a), color(t.bottom, a), 0, vertical());
        if (t.shape == L"glass") c.gradient(vertical() ? Rect{0, 0, w * .45f, h} : Rect{0, 0, w, h * .45f}, color(0xFFFFFF, .28f), color(0xFFFFFF, .06f), 0, vertical());
        if (t.shape == L"bevel") bevel(c, all, false); else { auto l = color(t.line, t.shape == L"glass" ? .8f : 1); switch (edge()) { case bar::Edge::Top: c.line(0, h - .5f, w, h - .5f, l); break; case bar::Edge::Bottom: c.line(0, .5f, w, .5f, l); break; case bar::Edge::Left: c.line(w - .5f, 0, w - .5f, h, l); break; case bar::Edge::Right: c.line(.5f, 0, .5f, h, l); break; } }
        auto hot = [&](Part p, size_t i) { return hover_ == Spot{p, i}; }; auto pressed = [&](Part p, size_t i) { return down_ == Spot{p, i}; };
        for (size_t i = 0; i < places_.buttons.size(); ++i) {
            auto r = rect(places_.buttons[i]); auto& b = s_.buttons[i]; bool first = b == L"start"; back(c, r, hot(Part::Button, i), pressed(Part::Button, i), first && t.shape == L"bevel");
            wchar_t g = first ? 0xE80A : b == L"search" ? 0xE721 : 0xE8B7; float gs = std::min(iconSize() * .8f, 20.f);
            if (first && !t.start.empty() && !vertical()) { float tw = r.w - 30; if (t.shape == L"bevel") { c.glyph(g, {r.x + 4, r.y, 18, r.h}, 12, color(t.accent)); c.text(t.start, {r.x + 24, r.y, tw, r.h}, font(0, 700), color(t.text)); } else c.text(t.start, r, font(0, 700, ui::Align::Center), color(t.accent)); continue; }
            if (first && t.shape == L"glass") { float d = std::min(r.w, r.h) - 2; Rect o{r.x + (r.w - d) / 2, r.y + (r.h - d) / 2, d, d}; c.gradient(o, color(hot(Part::Button, i) ? 0x8FD6FF : 0x5FB2EC), color(0x14538A), d / 2); c.frame(o, color(0xFFFFFF, .55f), 1.2f, d / 2); c.glyph(g, o, gs * .85f, color(0xFFFFFF)); continue; }
            c.glyph(g, r, gs, color(first ? t.accent : t.text));
        }
        for (size_t i = 0; i < places_.tasks.size(); ++i) task(c, rect(places_.tasks[i]), groups_[i], hot(Part::Task, i), pressed(Part::Task, i));
        if (places_.hidden) { auto r = rect(places_.more); back(c, r, hot(Part::More, 0), pressed(Part::More, 0), false); c.text(std::format(L"+{}", places_.hidden), r, font(10.5f, 600, ui::Align::Center), color(t.text)); }
        for (size_t i = 0; i < places_.widgets.size(); ++i) if (!places_.widgets[i].empty()) widget(c, rect(places_.widgets[i]), s_.widgets[i], hot(Part::Widget, i));
    }
    void task(ui::Canvas& c, const Rect& r, const bar::Group& g, bool hot, bool pressed) {
        auto& t = s_.theme; bool running = !g.windows.empty(), on = false, calls = false; for (auto& w : g.windows) { on |= w.hwnd == s_.active && !w.minimized; calls |= s_.calling.contains(w.hwnd); }
        back(c, r, hot, on || pressed, running); if (calls) { auto o = color(0xF08C2E, .55f); c.fill(r.inset(1, 1), o, t.shape == L"round" ? 6.f : 0.f); }
        float z = iconSize(); Rect icon = labels() ? Rect{r.x + 8, r.y + (r.h - z) / 2, z, z} : Rect{r.x + (r.w - z) / 2, r.y + (r.h - z) / 2, z, z};
        if (HBITMAP b = g.app.empty() ? nullptr : s_.icons->app(g.app, px(z))) c.bitmap(b, icon); else c.glyph(0xECAA, icon, z * .8f, color(t.dim));
        if (labels()) { auto s = g.windows.empty() ? s_.nameOfApp(g.app) : g.windows[0].title; c.text(s, {icon.right() + 7, r.y, r.right() - icon.right() - 12, r.h}, font(0, on && t.shape == L"bevel" ? 700 : 400), color(t.text)); }
        if (running && t.shape != L"bevel" && t.shape != L"glass") {
            float len = on ? (t.shape == L"square" ? 1.f : .42f) : g.windows.size() > 1 ? .28f : .14f; auto k = color(on ? t.accent : t.dim); float th = 3;
            if (vertical()) { float l = r.h * len, x = edge() == bar::Edge::Left ? 0 : c.width() - th; c.fill({x, r.y + (r.h - l) / 2, th, l}, k, t.shape == L"square" ? 0 : th / 2); }
            else { float l = r.w * len, y = edge() == bar::Edge::Top ? r.bottom() - th : r.bottom() - th; c.fill({r.x + (r.w - l) / 2, y, l, th}, k, t.shape == L"square" ? 0 : th / 2); }
        }
        if (g.windows.size() > 1 && (t.shape == L"bevel" || t.shape == L"glass")) c.text(std::to_wstring(g.windows.size()), {r.right() - 14, r.bottom() - 14, 12, 12}, font(9, 700, ui::Align::Center), color(t.text));
    }
    void fit(ui::Canvas& c, const std::wstring& s, const Rect& r, ui::Font f, ui::Color k) const { float w = c.measure(s, f); if (w > r.w && w > 0) f.size = std::max(7.f, f.size * r.w / w * .98f); c.text(s, r, f, k); }
    void widget(ui::Canvas& c, const Rect& r, const std::wstring& name, bool hot) const {
        auto& t = s_.theme; auto v = view(name); auto k = v.warn ? color(0xF0862E) : color(t.text), dim = color(t.dim); if (hot) back(c, r, true, false, false); if (t.shape == L"bevel" && name == L"clock") bevel(c, r, true);
        auto mid = font(0, 400, ui::Align::Center); bool two = thickness() >= 36 || vertical();
        if (v.glyph) { if (vertical()) { c.glyph(v.glyph, {r.x, r.y + 3, r.w, 16}, 14, k); fit(c, v.big, {r.x, r.y + 19, r.w, 16}, font(10.5f, 400, ui::Align::Center), k); } else { c.glyph(v.glyph, {r.x + 4, r.y, 18, r.h}, 14, k); c.text(v.big, {r.x + 25, r.y, r.w - 25, r.h}, font(), k); } return; }
        if (!two) { c.text(name == L"clock" ? v.big : v.less + L" " + v.big, r, mid, k); return; }
        float y = r.y + r.h / 2; fit(c, v.big, {r.x + 2, y - 16, r.w - 4, 17}, font(0, name == L"clock" ? 400 : 600, ui::Align::Center), k); fit(c, v.less, {r.x + 2, y, r.w - 4, 15}, font(10.5f, 400, ui::Align::Center), dim);
    }

    // ------------------------------------------------------------ doing things
    std::wstring describe(const Spot& s) {
        if (s.part == Part::Button) return s_.buttons[s.index] == L"start" ? L"Start" : s_.buttons[s.index] == L"search" ? L"Search" : L"Files";
        if (s.part == Part::Task && s.index < groups_.size()) { auto& g = groups_[s.index]; return g.windows.size() == 1 ? g.windows[0].title : g.windows.empty() ? s_.nameOfApp(g.app) : std::format(L"{}: {} windows", s_.nameOfApp(g.app), g.windows.size()); }
        if (s.part == Part::More) return std::format(L"{} more", places_.hidden);
        if (s.part == Part::Widget) { auto& n = s_.widgets[s.index]; if (n == L"clock") return bar::dateText(true); if (n == L"cpu") return L"Processor. Click for the system monitor"; if (n == L"memory") return std::format(L"Memory: {} of {} in use", formatBytes(s_.now.memoryUsed), formatBytes(s_.now.memoryTotal)); if (n == L"volume") return L"Volume. Scroll to change it, click to mute"; if (n == L"battery") return s_.battery.charging ? L"Battery, charging" : L"Battery"; }
        return {};
    }
    POINT corner(const bar::Box& b) const { POINT p{px(b.x), px(b.y)}; ClientToScreen(h_, &p); if (edge() == bar::Edge::Top) p.y = at_.bottom; if (edge() == bar::Edge::Left) p.x = at_.right; return p; }
    int choose(POINT at, const std::vector<std::pair<int, std::wstring>>& items, const std::vector<int>& on = {}) {
        HWND before = GetForegroundWindow(); SetForegroundWindow(h_); int r = ui::menu(h_, at, items, on); if (before && GetForegroundWindow() == h_) SetForegroundWindow(before);   // typing goes on where it was
        return r;
    }
    void pick(const bar::Group& g, const bar::Box& at) {
        if (g.windows.empty()) { if (auto r = bar::launch(g.app); !r) ui::tell(h_, L"This program did not start", r.error().text(), true); return; }
        if (g.windows.size() == 1) { auto& w = g.windows[0]; s_.calling.erase(w.hwnd); if (w.hwnd == s_.active && !IsIconic(w.hwnd)) bar::minimize(w.hwnd); else bar::bringUp(w.hwnd); return; }
        std::vector<std::pair<int, std::wstring>> m; auto all = g.windows; for (size_t i = 0; i < all.size() && i < 40; ++i) m.push_back({(int)i + 1, all[i].title}); if (int k = choose(corner(at), m)) bar::bringUp(all[(size_t)k - 1].hwnd);
    }
    void click(const Spot& s) {
        Shared::Busy busy(s_.busy);
        if (s.part == Part::Button) { auto& b = s_.buttons[s.index]; if (b == L"start") { INPUT i[2]{}; i[0].type = i[1].type = INPUT_KEYBOARD; i[0].ki.wVk = i[1].ki.wVk = VK_LWIN; i[1].ki.dwFlags = KEYEVENTF_KEYUP; SendInput(2, i, sizeof(INPUT)); } else start(h_, b == L"search" ? L"wincore-search.exe" : L"wincore-files.exe"); }
        if (s.part == Part::Task && s.index < groups_.size()) pick(bar::Group(groups_[s.index]), places_.tasks[s.index]);
        if (s.part == Part::More) { std::vector<std::pair<int, std::wstring>> m; auto all = groups_; for (size_t i = places_.tasks.size(); i < all.size(); ++i) m.push_back({(int)i + 1, all[i].windows.size() == 1 ? all[i].windows[0].title : s_.nameOfApp(all[i].app)}); auto at = places_.more; if (int k = choose(corner(at), m)) pick(all[(size_t)k - 1], at); }
        if (s.part == Part::Widget) {
            auto n = s_.widgets[s.index]; if (n == L"cpu" || n == L"memory") start(h_, L"wincore-monitor.exe"); if (n == L"volume" && s_.volume) s_.volume->toggleMute(); if (n == L"battery") (void)openWithShell(L"ms-settings:powersleep");
            if (n == L"clock") { auto& b = places_.widgets[s.index]; POINT a{px(b.x), px(b.y)}, z{px(b.x + b.w), px(b.y + b.h)}; ClientToScreen(h_, &a); ClientToScreen(h_, &z); calendar_ = std::make_unique<Calendar>(); calendar_->open({a.x, a.y, z.x, z.y}, h_); }
        }
    }
    void savePinned() { Json a = Json::array(); for (auto& p : s_.pinned) a.push(p); if (auto r = Config::set(L"bar.pinned", std::move(a)); !r) ui::tell(h_, L"This was not saved", r.error().text(), true); }
    void taskMenu(const bar::Group& g, POINT at) {
        Shared::Busy busy(s_.busy);
        std::vector<std::pair<int, std::wstring>> m; if (!g.app.empty()) m = {{1, g.windows.empty() ? L"Open" : L"New window"}, {2, g.pinned ? L"Unpin from the bar" : L"Pin to the bar"}}; if (!g.windows.empty()) { if (!m.empty()) m.push_back({0, L""}); m.push_back({3, g.windows.size() == 1 ? L"Close window" : L"Close all windows"}); }
        switch (choose(at, m)) {
            case 1: if (auto r = bar::launch(g.app); !r) ui::tell(h_, L"This program did not start", r.error().text(), true); break;
            case 2: if (g.pinned) std::erase_if(s_.pinned, [&](auto& p) { return iequals(p, g.app); }); else s_.pinned.push_back(g.app); savePinned(); break;
            case 3: for (auto& w : g.windows) bar::close(w.hwnd); break;   // asks each program politely, so unsaved work is safe
        }
    }
    void barMenu(POINT at) {
        Shared::Busy busy(s_.busy);
        std::vector<std::pair<int, std::wstring>> m{{1, L"Bar settings…"}, {2, L"System monitor"}, {0, L""}}; std::vector<int> on; static const std::pair<const wchar_t*, const wchar_t*> edges[] = {{L"top", L"At the top"}, {L"bottom", L"At the bottom"}, {L"left", L"At the left"}, {L"right", L"At the right"}};
        for (int i = 0; i < 4; ++i) { m.push_back({10 + i, edges[i].second}); if (s_.config.str(L"bar.edge") == edges[i].first) on.push_back(10 + i); } m.push_back({0, L""});
        auto all = bar::themes(); for (size_t i = 0; i < all.size() && i < 30; ++i) { m.push_back({100 + (int)i, all[i].name}); if (all[i].name == s_.theme.name) on.push_back(100 + (int)i); } m.push_back({0, L""}); m.push_back({3, L"Close the bar and use only Windows' taskbar"});
        int k = choose(at, m, on); Status r; if (k == 1) start(h_, L"wincore.exe", {L"--page", L"bar"}); if (k == 2) start(h_, L"wincore-monitor.exe"); if (k >= 10 && k < 14) r = Config::set(L"bar.edge", edges[k - 10].first); if (k >= 100) r = bar::applyTheme(all[(size_t)k - 100]); if (k == 3) r = Config::set(L"bar.enabled", false);
        if (!r) ui::tell(h_, L"This was not saved", r.error().text(), true);
    }
    void paint(ui::Canvas& c) override { picture(c); }   // only when another program asks for a picture of the bar
    std::optional<LRESULT> notify(NMHDR* n) override { if (n->code == TTN_GETDISPINFOW) { tipText_ = describe(hover_); reinterpret_cast<NMTTDISPINFOW*>(n)->lpszText = tipText_.data(); return 0; } return {}; }
    LRESULT handle(UINT m, WPARAM w, LPARAM l) override {
        auto spot = [&] { return spotAt(dip(GET_X_LPARAM(l)), dip(GET_Y_LPARAM(l))); };
        switch (m) {
            case bar::kBarMessage: if (w == ABN_POSCHANGED) settle(); if (w == ABN_FULLSCREENAPP) { covered_ = l != 0; SetWindowPos(h_, covered_ ? HWND_BOTTOM : HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); } return 0;
            case WM_DPICHANGED: scale_ = (float)HIWORD(w) / 96; canvas_.forgetIcons(); settle(); return 0;
            case WM_WINDOWPOSCHANGED: if (reserved_) { APPBARDATA d{sizeof d}; d.hWnd = h_; SHAppBarMessage(ABM_WINDOWPOSCHANGED, &d); } break;
            case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
            case WM_MOUSEMOVE: { auto s = spot(); if (!tracking_) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h_, 0}; tracking_ = TrackMouseEvent(&t); } if (s != hover_) { hover_ = s; SendMessageW(tip_, TTM_POP, 0, 0); draw(); } return 0; }
            case WM_MOUSELEAVE: tracking_ = false; hover_ = down_ = {}; draw(); return 0;
            case WM_LBUTTONDOWN: down_ = spot(); draw(); return 0;
            case WM_LBUTTONUP: { auto s = spot(); bool same = s == down_ && s.part != Part::None; down_ = {}; draw(); if (same) click(s); return 0; }
            case WM_MBUTTONUP: if (auto s = spot(); s.part == Part::Task && s.index < groups_.size() && !groups_[s.index].app.empty()) (void)bar::launch(groups_[s.index].app); return 0;
            case WM_RBUTTONUP: { auto s = spot(); POINT p; GetCursorPos(&p); if (s.part == Part::Task && s.index < groups_.size()) taskMenu(bar::Group(groups_[s.index]), p); else barMenu(p); return 0; }
            case WM_MOUSEWHEEL: { POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(h_, &p); auto s = spotAt(dip(p.x), dip(p.y)); if (s.part == Part::Widget && s_.widgets[s.index] == L"volume" && s_.volume) s_.volume->step(GET_WHEEL_DELTA_WPARAM(w) > 0 ? 2 : -2); return 0; }
            case WM_CLOSE: PostQuitMessage(0); return 0;
        }
        return Window::handle(m, w, l);
    }
};

// An invisible window that keeps the shared numbers fresh and the bars in step with monitors, settings and Explorer.
class Keeper : public ui::Window {
    enum Timer { Windows = 1, Numbers, Clock, Later, Screens }; Shared s_; std::vector<std::unique_ptr<BarWindow>> bars_; std::vector<HWINEVENTHOOK> hooks_; std::unique_ptr<monitor::Sampler> sampler_; UINT explorer_ = RegisterWindowMessageW(L"TaskbarCreated"), shell_ = RegisterWindowMessageW(L"SHELLHOOK"); static inline Keeper* self_ = nullptr;
public:
    explicit Keeper(bool pin) { s_.pin = pin; self_ = this; }
    ~Keeper() override { for (auto h : hooks_) UnhookWinEvent(h); bars_.clear(); if (h_) { DeregisterShellHookWindow(h_); DestroyWindow(h_); } self_ = nullptr; }
    bool open() {
        if (!createAt(L"WinCore bar keeper", WS_POPUP, WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, {0, 0, 1, 1}, nullptr)) return false;
        s_.icons = std::make_unique<ui::Icons>(dispatcher(), [this] { redraw(); }); auto d = dispatcher(); s_.volume = std::make_unique<bar::Volume>([d, this] { d->post([this] { redraw(); }); });
        for (auto [a, b] : {std::pair{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND}, {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND}, {EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE}, {EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE}, {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED}})
            if (auto h = SetWinEventHook(a, b, nullptr, [](HWINEVENTHOOK, DWORD e, HWND w, LONG o, LONG c, DWORD, DWORD) { if (self_ && o == OBJID_WINDOW && !c && w) self_->changed(e, w); }, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS)) hooks_.push_back(h);
        RegisterShellHookWindow(h_); settingsChanged(); return !bars_.empty();
    }
private:
    void redraw() { for (auto& b : bars_) b->draw(); }
    void changed(DWORD e, HWND w) {
        if (e == EVENT_OBJECT_NAMECHANGE && std::ranges::find(s_.windows, w, &bar::AppWindow::hwnd) == s_.windows.end()) return;   // most name changes are not about window titles
        if (e == EVENT_SYSTEM_FOREGROUND) s_.calling.erase(w); SetTimer(h_, Windows, 60, nullptr);   // one refresh for a burst of events
    }
    void readWindows() { s_.windows = s_.tasks.windows(); if (HWND a = GetForegroundWindow()) { DWORD p = 0; GetWindowThreadProcessId(a, &p); if (p != GetCurrentProcessId()) s_.active = GetAncestor(a, GA_ROOTOWNER); } std::erase_if(s_.calling, [](HWND h) { return !IsWindow(h); }); }
    bool has(const wchar_t* w) const { return std::ranges::find(s_.widgets, w) != s_.widgets.end(); }
    void readNumbers() { if (sampler_) s_.now = sampler_->totals(); s_.battery = bar::battery(); }
    void nextClock() { SYSTEMTIME t; GetLocalTime(&t); SetCoalescableTimer(h_, Clock, s_.config.on(L"bar.clockSeconds") ? 1000 - t.wMilliseconds : (60 - t.wSecond) * 1000 - t.wMilliseconds + 20, nullptr, TIMERV_DEFAULT_COALESCING); }
    void settingsChanged() override {
        if (s_.busy) { SetTimer(h_, Later, 200, nullptr); return; }
        s_.config = Config::load(); if (!s_.pin && !s_.config.on(L"bar.enabled")) { PostQuitMessage(0); return; }
        s_.theme = bar::currentTheme(s_.config); s_.pinned = s_.config.list(L"bar.pinned"); s_.widgets = s_.config.list(L"bar.widgets"); s_.buttons = s_.config.list(L"bar.buttons"); std::erase_if(s_.buttons, [](auto& b) { return b != L"start" && b != L"search" && b != L"files"; });
        bool measure = has(L"cpu") || has(L"memory"); if (measure != (sampler_ != nullptr)) sampler_ = measure ? std::make_unique<monitor::Sampler>(false) : nullptr; if (measure) SetCoalescableTimer(h_, Numbers, 2000, nullptr, 500); else KillTimer(h_, Numbers);
        auto hide = s_.config.on(L"bar.hideWindowsTaskbar"); if (hide) { if (auto r = journal::setTaskbarAutoHide(L"bar", true); !r) logWarn(L"Windows' taskbar stays visible: {}", r.error().text()); } else if (!journal::pending(L"bar").empty()) journal::undo(L"bar");
        readWindows(); readNumbers(); nextClock(); build();
    }
    void build() { bars_.clear(); for (auto& m : bar::monitors()) if (m.primary || s_.config.on(L"bar.allMonitors")) { auto b = std::make_unique<BarWindow>(s_, m); if (b->open()) bars_.push_back(std::move(b)); } redraw(); }
    LRESULT handle(UINT m, WPARAM w, LPARAM l) override {
        if (m == explorer_) { logInfo(L"Explorer started again"); for (auto& b : bars_) b->claim(); return 0; }
        if (m == shell_ && (w & 0x7FFF) == 6 && (w & 0x8000)) { s_.calling.insert((HWND)l); redraw(); return 0; }   // HSHELL_FLASH
        switch (m) {
            case WM_TIMER: if (w == Windows) { KillTimer(h_, Windows); readWindows(); redraw(); } if (w == Numbers) { readNumbers(); redraw(); } if (w == Later) { KillTimer(h_, Later); settingsChanged(); } if (w == Screens && !s_.busy) { KillTimer(h_, Screens); readWindows(); build(); } if (w == Clock) { nextClock(); if (!sampler_) readNumbers(); redraw(); } return 0;
            case WM_DISPLAYCHANGE: SetTimer(h_, Screens, 500, nullptr); return 0;   // after the screens have settled
            case WM_POWERBROADCAST: readNumbers(); redraw(); return TRUE; case WM_TIMECHANGE: nextClock(); redraw(); return 0;
            case WM_ENDSESSION: case WM_CLOSE: PostQuitMessage(0); return 0;
        }
        return Window::handle(m, w, l);
    }
};

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    auto args = commandArgs(); bool pin = std::ranges::find(args, L"--pin") != args.end(); Handle one; std::unique_ptr<Keeper> k;
    int r = ui::runApp(L"bar", [&] {
        one = claimProgram(L"bar"); if (!one) { logInfo(L"The bar is already running"); return false; }
        onCrash([] { for (auto h : gBars) if (h) bar::release(h); (void)runProgram(join(exeFolder(), L"wincore-cli.exe"), {L"undo", L"bar"}, CREATE_NO_WINDOW); });
        if (!pin && !Config::load().on(L"bar.enabled")) (void)Config::set(L"bar.enabled", true);   // starting it by hand means switching it on
        k = std::make_unique<Keeper>(pin); return k->open(); }, [&] { k.reset(); });
    if (one && !journal::pending(L"bar").empty()) journal::undo(L"bar");
    return r;
}
