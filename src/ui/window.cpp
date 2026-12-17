#include "window.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include <dwmapi.h>
#include <ole2.h>
#include <shobjidl.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
namespace wc::ui {
static constexpr UINT kCall = WM_APP + 1;
static constexpr wchar_t kClass[] = L"WinCore.Window";

static Color sys(int i) { COLORREF c = GetSysColor(i); return rgb((uint32_t)GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c)); }
Palette currentPalette(const std::wstring& look) {
    Palette p;
    HIGHCONTRASTW hc{sizeof hc};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON)) {
        p.contrast = true; p.window = p.panel = sys(COLOR_WINDOW); p.control = sys(COLOR_BTNFACE); p.hot = p.selection = p.accent = sys(COLOR_HIGHLIGHT);
        p.text = p.dim = p.border = sys(COLOR_WINDOWTEXT); p.onAccent = sys(COLOR_HIGHLIGHTTEXT); p.danger = p.good = p.warn = p.text; p.dark = brightness(p.window) < .5f;
        return p;
    }
    DWORD light = 1, n = sizeof light;   // the value Windows documents for desktop programs that follow light and dark mode
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &n);
    p.dark = look == L"dark" || (look != L"light" && !light);
    DWORD accent = 0; BOOL opaque; Color a = rgb(0x0067C0);
    if (SUCCEEDED(DwmGetColorizationColor(&accent, &opaque)) && (accent & 0xFFFFFF)) a = rgb(accent & 0xFFFFFF);
    if (p.dark) {
        p.window = rgb(0x1E1F22); p.panel = rgb(0x27282C); p.control = rgb(0x34363B); p.hot = rgb(0x3E4046); p.border = rgb(0x44474D); p.text = rgb(0xF1F2F4); p.dim = rgb(0xA9ADB5);
        p.danger = rgb(0xFF8A80); p.good = rgb(0x7BD88F); p.warn = rgb(0xFFC66D);
        while (brightness(a) < .55f) a = mix(a, rgb(0xFFFFFF), .15f);
    } else {
        p.window = rgb(0xFAFAFB); p.panel = rgb(0xF1F2F4); p.control = rgb(0xFFFFFF); p.hot = rgb(0xE9EBEE); p.border = rgb(0xD5D8DD); p.text = rgb(0x1B1C1F); p.dim = rgb(0x5C6068);
        p.danger = rgb(0xB3261E); p.good = rgb(0x1B7F3B); p.warn = rgb(0x8A5A00);
        while (brightness(a) > .45f) a = mix(a, rgb(0x000000), .15f);
    }
    p.accent = a; p.onAccent = brightness(a) > .5f ? rgb(0x101114) : rgb(0xFFFFFF); p.selection = mix(p.window, a, p.dark ? .30f : .18f);
    return p;
}

void Dispatcher::post(std::function<void()> fn) {
    std::scoped_lock l(m_);
    if (!hwnd_) return;
    queue_.push_back(std::move(fn));
    if (queue_.size() == 1) PostMessageW(hwnd_, kCall, 0, 0);
}

Window::Window() { colors_ = currentPalette(Config::load().str(L"general.appearance")); }
Window::~Window() {
    { std::scoped_lock l(dispatcher_->m_); dispatcher_->hwnd_ = nullptr; dispatcher_->queue_.clear(); }
    if (h_) { SetWindowLongPtrW(h_, GWLP_USERDATA, 0); DestroyWindow(h_); }
    DeleteObject(font_); DeleteObject(back_); DeleteObject(panel_);
}
Rect Window::client() const { RECT r; GetClientRect(h_, &r); return {0, 0, dip(r.right), dip(r.bottom)}; }
bool Window::create(const wchar_t* title, DWORD style, DWORD ex, float w, float h, HWND owner) {
    POINT p; GetCursorPos(&p); HMONITOR mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST); MONITORINFO mi{sizeof mi}; GetMonitorInfoW(mon, &mi);
    HDC dc = GetDC(nullptr); float s = (float)GetDeviceCaps(dc, LOGPIXELSX) / 96; ReleaseDC(nullptr, dc);
    int cw = std::min((int)(w * s), (int)(mi.rcWork.right - mi.rcWork.left)), ch = std::min((int)(h * s), (int)(mi.rcWork.bottom - mi.rcWork.top));
    RECT r{(mi.rcWork.left + mi.rcWork.right - cw) / 2, (mi.rcWork.top + mi.rcWork.bottom - ch) / 2, 0, 0}; r.right = r.left + cw; r.bottom = r.top + ch;
    if (!createAt(title, style, ex, r, owner)) return false;
    if (std::fabs(scale_ - s) > .01f) SetWindowPos(h_, nullptr, r.left, r.top, px(w), px(h), SWP_NOZORDER | SWP_NOACTIVATE);   // the monitor has another DPI
    return true;
}
bool Window::createAt(const wchar_t* title, DWORD style, DWORD ex, const RECT& r, HWND parent) {
    static const ATOM a = [] {
        WNDCLASSEXW c{sizeof c}; c.style = CS_DBLCLKS; c.lpfnWndProc = proc; c.hInstance = GetModuleHandleW(nullptr); c.hCursor = LoadCursorW(nullptr, IDC_ARROW); c.lpszClassName = kClass;
        c.hIcon = LoadIconW(c.hInstance, MAKEINTRESOURCEW(1)); c.hIconSm = (HICON)LoadImageW(c.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
        return RegisterClassExW(&c); }();
    if (!a) return false;
    return CreateWindowExW(ex, kClass, title, style | WS_CLIPCHILDREN, r.left, r.top, r.right - r.left, r.bottom - r.top, parent, nullptr, GetModuleHandleW(nullptr), this) != nullptr;
}
void Window::makeFonts() {
    DeleteObject(font_);
    LOGFONTW f{}; f.lfHeight = -px(12.5f); f.lfQuality = CLEARTYPE_QUALITY; wcscpy_s(f.lfFaceName, L"Segoe UI"); font_ = CreateFontIndirectW(&f);
    for (auto& [h, i] : buttons_) SendMessageW(h, WM_SETFONT, (WPARAM)font_, TRUE);
    for (auto& [h, i] : labels_) SendMessageW(h, WM_SETFONT, (WPARAM)font_, TRUE);
    for (auto h : edits_) SendMessageW(h, WM_SETFONT, (WPARAM)font_, TRUE);
    for (auto h : lists_) SendMessageW(h, WM_SETFONT, (WPARAM)font_, TRUE);
}
void Window::applyLook() {
    colors_ = currentPalette(Config::load().str(L"general.appearance"));
    if (!ownBackground_) background_ = colors_.window;
    DeleteObject(back_); DeleteObject(panel_); back_ = CreateSolidBrush(ref(background_)); panel_ = CreateSolidBrush(ref(colors_.control));
    BOOL dark = colors_.dark; DwmSetWindowAttribute(h_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    // The dark scroll bar look has no official name. If a Windows version drops it, scroll bars are simply light.
    const wchar_t* t = colors_.contrast ? nullptr : colors_.dark ? L"DarkMode_Explorer" : L"Explorer";
    for (HWND l : lists_) {
        SetWindowTheme(l, t, nullptr);
        ListView_SetBkColor(l, ref(background_)); ListView_SetTextBkColor(l, ref(background_)); ListView_SetTextColor(l, ref(colors_.text));
        InvalidateRect(ListView_GetHeader(l), nullptr, TRUE);
    }
    for (HWND e : edits_) SetWindowTheme(e, t, nullptr);
    RedrawWindow(h_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
}

LRESULT CALLBACK Window::proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) {
        auto* self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        self->h_ = h; { std::scoped_lock g(self->dispatcher_->m_); self->dispatcher_->hwnd_ = h; }
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
        self->scale_ = (float)GetDpiForWindow(h) / 96; self->makeFonts();
    }
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self) return DefWindowProcW(h, m, w, l);
    LRESULT r = self->handle(m, w, l);
    if (m == WM_NCDESTROY) { SetWindowLongPtrW(h, GWLP_USERDATA, 0); std::scoped_lock g(self->dispatcher_->m_); self->dispatcher_->hwnd_ = nullptr; self->h_ = nullptr; }
    return r;
}
LRESULT Window::handle(UINT m, WPARAM w, LPARAM l) {
    if (m == settingsChangedMessage()) { applyLook(); settingsChanged(); return 0; }
    if (m == quitMessage()) { quitAsked(); return 0; }
    switch (m) {
        case WM_CREATE: applyLook(); return 0;
        case kCall: {
            std::vector<std::function<void()>> q;
            { std::scoped_lock g(dispatcher_->m_); q.swap(dispatcher_->queue_); }
            for (auto& f : q) f();
            return 0;
        }
        case WM_SIZE: if (w != SIZE_MINIMIZED) { layout(); repaint(); } return 0;
        case WM_DPICHANGED: {
            scale_ = (float)HIWORD(w) / 96; makeFonts(); canvas_.forgetIcons();
            auto* r = reinterpret_cast<RECT*>(l); SetWindowPos(h_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            layout(); repaint(); return 0;
        }
        case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE: case WM_THEMECHANGED: case WM_DWMCOLORIZATIONCOLORCHANGED: if (!(currentPalette(Config::load().str(L"general.appearance")).window == colors_.window)) applyLook(); return 0;
        case WM_ACTIVATE: if (HWND f = GetFocus(); LOWORD(w) == WA_INACTIVE && IsChild(h_, f)) lastFocus_ = f; break;
        case WM_SETFOCUS: if (IsChild(h_, lastFocus_)) SetFocus(lastFocus_); return 0;   // Windows gives a window that comes back the keyboard, but not its control
        case WM_ERASEBKGND: return 1;
        case WM_PRINTCLIENT: case WM_PAINT: {
            PAINTSTRUCT p{}; HDC dc = m == WM_PAINT ? BeginPaint(h_, &p) : (HDC)w;
            RECT r; GetClientRect(h_, &r);
            if (!IsRectEmpty(&r)) { canvas_.begin(r.right, r.bottom, scale_, background_); paint(canvas_); canvas_.end(); canvas_.copyTo(dc); }
            if (m == WM_PAINT) EndPaint(h_, &p);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            auto it = labels_.find((HWND)l); bool ro = it == labels_.end();   // a read-only edit asks as "static" too
            SetBkColor((HDC)w, ref(ro ? colors_.control : background_)); SetTextColor((HDC)w, ref(!ro && it->second ? colors_.dim : colors_.text));
            return (LRESULT)(ro ? panel_ : back_);
        }
        case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: SetBkColor((HDC)w, ref(colors_.control)); SetTextColor((HDC)w, ref(colors_.text)); return (LRESULT)panel_;
        case WM_CTLCOLORBTN: return (LRESULT)back_;
        case WM_COMMAND: command(LOWORD(w), HIWORD(w), (HWND)l); return 0;
        case WM_NOTIFY: {
            auto* n = reinterpret_cast<NMHDR*>(l);
            if (n->code == NM_CUSTOMDRAW) {
                if (buttons_.contains(n->hwndFrom)) return drawButton(reinterpret_cast<NMCUSTOMDRAW*>(l));
            }
            if (auto r = notify(n)) return *r;
            return DefWindowProcW(h_, m, w, l);
        }
    }
    return DefWindowProcW(h_, m, w, l);
}

// Header cells are painted through the list's own notifications, which arrive at the list, not at us.
static LRESULT CALLBACK listProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    if (m == WM_NOTIFY && reinterpret_cast<NMHDR*>(l)->code == NM_CUSTOMDRAW) {
        auto* d = reinterpret_cast<NMCUSTOMDRAW*>(l); auto* p = reinterpret_cast<const Palette*>(data);
        if (d->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
        if (d->dwDrawStage == CDDS_POSTPAINT && !p->contrast) {   // the empty part right of the last column
            HWND head = d->hdr.hwndFrom; RECT all, last{}; GetClientRect(head, &all); if (int n = Header_GetItemCount(head)) Header_GetItemRect(head, n - 1, &last);
            all.left = last.right; HBRUSH b = CreateSolidBrush(ref(p->panel)); FillRect(d->hdc, &all, b); DeleteObject(b); return CDRF_DODEFAULT;
        }
        if (d->dwDrawStage == CDDS_ITEMPREPAINT && !p->contrast) {
            HBRUSH b = CreateSolidBrush(ref(d->uItemState & CDIS_HOT ? p->hot : p->panel)); FillRect(d->hdc, &d->rc, b); DeleteObject(b);
            wchar_t t[128]; HDITEMW i{}; i.mask = HDI_TEXT | HDI_FORMAT; i.pszText = t; i.cchTextMax = 128;
            Header_GetItem(d->hdr.hwndFrom, (int)d->dwItemSpec, &i);
            RECT r = d->rc; int pad = GetDpiForWindow(h) * 8 / 96; r.left += pad; r.right -= pad;
            SetBkMode(d->hdc, TRANSPARENT); SetTextColor(d->hdc, ref(p->dim));
            std::wstring s = t; if (i.fmt & HDF_SORTUP) s += L"  ▲"; if (i.fmt & HDF_SORTDOWN) s += L"  ▼";
            DrawTextW(d->hdc, s.c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | ((i.fmt & HDF_JUSTIFYMASK) == HDF_RIGHT ? DT_RIGHT : DT_LEFT));
            return CDRF_SKIPDEFAULT;
        }
    }
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, listProc, 1);
    return DefSubclassProc(h, m, w, l);
}
LRESULT Window::drawButton(NMCUSTOMDRAW* d) {
    if (d->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
    auto& i = buttons_[d->hdr.hwndFrom]; HWND h = d->hdr.hwndFrom; RECT r; GetClientRect(h, &r);
    bool hot = d->uItemState & CDIS_HOT, down = d->uItemState & CDIS_SELECTED, off = d->uItemState & CDIS_DISABLED, on = checked(h);
    bool focus = (d->uItemState & CDIS_FOCUS) && !(SendMessageW(h_, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
    auto& c = small_; auto& p = colors_; auto t = textOf(h);
    const Color back = i.panel ? p.panel : background_; c.begin(r.right, r.bottom, scale_, back);
    Rect a{0, 0, c.width(), c.height()}; Color fg = off ? mix(p.dim, back, .4f) : p.text; Font f; f.size = 13;
    if (i.kind == Button::Toggle) {
        Rect sw{a.right() - 42, a.y + (a.h - 20) / 2, 40, 20};
        c.fill(sw, off ? p.border : on ? p.accent : hot ? p.hot : p.control, 10);
        if (!on || p.contrast) c.frame(sw, p.contrast ? p.text : p.dim, 1, 10);
        float k = on ? sw.right() - 16 : sw.x + 4; c.fill({k, sw.y + 4, 12, 12}, off ? back : on ? p.onAccent : p.dim, 6);
        c.text(t, {a.x + 2, a.y, a.w - 52, a.h}, f, fg);
    } else if (i.kind == Button::Tab) {
        if (on || hot || down) c.fill(a, on ? p.selection : p.hot, 6);
        if (on) c.fill({0, a.h / 2 - 8, 3, 16}, p.accent, 1.5f);
        if (p.contrast && on) fg = p.onAccent;
        if (i.glyph) c.glyph(i.glyph, {10, 0, 22, a.h}, 16, on && !p.contrast ? p.accent : fg);
        c.text(t, {i.glyph ? 42.f : 12.f, 0, a.w - 50, a.h}, f, fg);
    } else {
        bool strong = i.kind == Button::Accent || i.kind == Button::Danger; Color base = i.kind == Button::Accent ? p.accent : p.danger;
        if (strong) { c.fill(a, off ? p.border : mix(base, p.window, down ? .25f : hot ? .12f : 0), 6); fg = off ? p.dim : p.contrast ? p.onAccent : i.kind == Button::Accent ? p.onAccent : p.window; }
        else if (i.kind == Button::Flat) { if ((hot || down) && !off) c.fill(a, down ? p.border : p.hot, 6); if (hot && p.contrast) fg = p.onAccent; }
        else { c.fill(a, off ? p.panel : down ? p.border : hot ? p.hot : p.control, 6); c.frame(a, p.border, 1, 6); if (hot && p.contrast) fg = p.onAccent; }
        bool only = i.glyph && i.kind == Button::Flat;   // icon buttons keep their name for screen readers and the tooltip
        if (only) c.glyph(i.glyph, a, 15, fg);
        else if (i.glyph) { float tw = c.measure(t, f), x = (a.w - tw - 22) / 2; c.glyph(i.glyph, {x, 0, 16, a.h}, 14, fg); c.text(t, {x + 22, 0, tw + 4, a.h}, f, fg); }
        else { f.align = Align::Center; c.text(t, a.inset(6, 0), f, fg); }
    }
    if (focus) c.frame(a, p.text, 2, 6);
    c.end(); c.copyTo(d->hdc);
    return CDRF_SKIPDEFAULT;
}

HWND Window::button(int id, const wchar_t* text, Button kind, wchar_t glyph, const wchar_t* tipText) {
    DWORD s = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (kind == Button::Toggle ? BS_AUTOCHECKBOX : kind == Button::Tab ? BS_AUTORADIOBUTTON | BS_PUSHLIKE : BS_PUSHBUTTON);
    HWND h = CreateWindowExW(0, L"BUTTON", text, s, 0, 0, 10, 10, h_, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    buttons_[h] = {kind, glyph}; SendMessageW(h, WM_SETFONT, (WPARAM)font_, FALSE);
    if (tipText) tip(h, tipText); else if (kind == Button::Flat) tip(h, text);
    return h;
}
HWND Window::edit(int id, const wchar_t* hint, DWORD style) {
    HWND h = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 10, 10, h_, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    edits_.push_back(h); SendMessageW(h, WM_SETFONT, (WPARAM)font_, FALSE); Edit_SetCueBannerTextFocused(h, hint, TRUE);
    return h;
}
HWND Window::label(int id, const wchar_t* text, bool dim) {
    HWND h = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX | SS_ENDELLIPSIS, 0, 0, 10, 10, h_, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    labels_[h] = dim; SendMessageW(h, WM_SETFONT, (WPARAM)font_, FALSE); return h;
}
HWND Window::list(int id, DWORD style, std::initializer_list<std::pair<const wchar_t*, float>> cols) {
    HWND h = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_OWNERDATA | style, 0, 0, 10, 10, h_, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    ListView_SetExtendedListViewStyle(h, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP | LVS_EX_LABELTIP);
    int n = 0;
    for (auto& [name, w] : cols) {   // a negative width means numbers, aligned right
        LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT; c.pszText = const_cast<wchar_t*>(name); c.cx = px(std::fabs(w)); c.fmt = w < 0 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        ListView_InsertColumn(h, n++, &c);
    }
    SetWindowSubclass(h, listProc, 1, (DWORD_PTR)&colors_);
    lists_.push_back(h); SendMessageW(h, WM_SETFONT, (WPARAM)font_, FALSE);
    return h;
}
void Window::place(HWND c, const Rect& r) const { SetWindowPos(c, nullptr, px(r.x), px(r.y), px(r.w), px(r.h), SWP_NOZORDER | SWP_NOACTIVATE); }
void Window::stretchColumn(HWND l, int col, float least, bool tight) const {
    RECT r; GetWindowRect(l, &r); int rest = r.right - r.left - (tight && ListView_GetItemCount(l) <= ListView_GetCountPerPage(l) ? 0 : GetSystemMetricsForDpi(SM_CXVSCROLL, (UINT)std::lround(96 * scale_))) - px(2), n = Header_GetItemCount(ListView_GetHeader(l));
    for (int i = 0; i < n; ++i) if (i != col) rest -= ListView_GetColumnWidth(l, i);
    if (int w = std::max(rest, px(least)); w != ListView_GetColumnWidth(l, col)) ListView_SetColumnWidth(l, col, w);
}
void Window::tip(HWND c, const wchar_t* text) {
    if (!tips_) tips_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, 0, 0, 0, 0, h_, nullptr, GetModuleHandleW(nullptr), nullptr);
    TTTOOLINFOW t{sizeof t}; t.uFlags = TTF_IDISHWND | TTF_SUBCLASS; t.hwnd = h_; t.uId = (UINT_PTR)c; t.lpszText = const_cast<wchar_t*>(text);
    SendMessageW(tips_, TTM_ADDTOOLW, 0, (LPARAM)&t);
}

std::wstring textOf(HWND c) { std::wstring s((size_t)GetWindowTextLengthW(c) + 1, 0); s.resize((size_t)GetWindowTextW(c, s.data(), (int)s.size())); return s; }
void setText(HWND c, const std::wstring& s) { if (textOf(c) != s) SetWindowTextW(c, s.c_str()); }
Answer question(HWND owner, const std::wstring& title, const std::wstring& text, const std::wstring& first, const std::wstring& second, bool warning) {
    TASKDIALOG_BUTTON b[] = {{101, first.c_str()}, {102, second.c_str()}}; TASKDIALOGCONFIG c{sizeof c};
    c.hwndParent = owner; c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT; c.dwCommonButtons = TDCBF_CANCEL_BUTTON; c.pszWindowTitle = L"WinCore";
    c.pszMainInstruction = title.c_str(); c.pszContent = text.c_str(); c.pButtons = b; c.cButtons = second.empty() ? 1u : 2u; c.pszMainIcon = warning ? TD_WARNING_ICON : nullptr;
    c.nDefaultButton = warning ? IDCANCEL : 101; int r = 0;
    if (FAILED(TaskDialogIndirect(&c, &r, nullptr, nullptr))) return Answer::Cancel;
    return r == 101 ? Answer::First : r == 102 ? Answer::Second : Answer::Cancel;
}
void tell(HWND owner, const std::wstring& title, const std::wstring& text, bool error) {
    TASKDIALOGCONFIG c{sizeof c}; c.hwndParent = owner; c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT; c.dwCommonButtons = TDCBF_OK_BUTTON;
    c.pszWindowTitle = L"WinCore"; c.pszMainInstruction = title.c_str(); c.pszContent = text.c_str(); c.pszMainIcon = error ? TD_ERROR_ICON : TD_INFORMATION_ICON;
    TaskDialogIndirect(&c, nullptr, nullptr, nullptr);
}
void Window::appear(bool quiet) const {
    if (quiet) { SetWindowLongPtrW(h_, GWL_EXSTYLE, GetWindowLongPtrW(h_, GWL_EXSTYLE) | WS_EX_NOACTIVATE); ShowWindow(h_, SW_SHOWNOACTIVATE); }
    else { ShowWindow(h_, SW_SHOW); SetForegroundWindow(h_); }
}
std::optional<std::wstring> pickFile(HWND owner, const std::wstring& title, const wchar_t* kind, const wchar_t* ending, const std::wstring& saveAs) {
    ComPtr<IFileDialog> d; DWORD o = 0; ComPtr<IShellItem> i; ComMem p; auto all = std::wstring(L"*.") + ending; COMDLG_FILTERSPEC f{kind, all.c_str()};
    if (FAILED(CoCreateInstance(saveAs.empty() ? CLSID_FileOpenDialog : CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return {};
    d->GetOptions(&o); d->SetOptions(o | FOS_FORCEFILESYSTEM); d->SetTitle(title.c_str()); d->SetFileTypes(1, &f); d->SetDefaultExtension(ending); if (!saveAs.empty()) d->SetFileName(saveAs.c_str());
    if (FAILED(d->Show(owner)) || FAILED(d->GetResult(&i)) || FAILED(i->GetDisplayName(SIGDN_FILESYSPATH, p.put()))) return {};
    return p.get();
}
std::optional<std::wstring> pickFolder(HWND owner, const std::wstring& title) {
    ComPtr<IFileOpenDialog> d; DWORD o = 0; ComPtr<IShellItem> i; ComMem p;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return {};
    d->GetOptions(&o); d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM); d->SetTitle(title.c_str());
    if (FAILED(d->Show(owner)) || FAILED(d->GetResult(&i)) || FAILED(i->GetDisplayName(SIGDN_FILESYSPATH, p.put()))) return {};
    return p.get();
}
void copyText(HWND owner, const std::wstring& s) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    if (HGLOBAL m = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * 2)) { memcpy(GlobalLock(m), s.c_str(), (s.size() + 1) * 2); GlobalUnlock(m); if (!SetClipboardData(CF_UNICODETEXT, m)) GlobalFree(m); }
    CloseClipboard();
}
void setRows(HWND l, int n, bool keep) {
    ListView_SetItemCountEx(l, n, LVSICF_NOSCROLL);
    if (!keep) { ListView_SetItemState(l, -1, 0, LVIS_SELECTED | LVIS_FOCUSED); if (n) { ListView_SetItemState(l, 0, LVIS_FOCUSED, LVIS_FOCUSED); ListView_EnsureVisible(l, 0, FALSE); } }
    InvalidateRect(l, nullptr, FALSE);
}
std::vector<int> selectedRows(HWND l) { std::vector<int> v; for (int i = -1; (i = ListView_GetNextItem(l, i, LVNI_SELECTED)) >= 0;) v.push_back(i); return v; }
void selectRow(HWND l, int r) { ListView_SetItemState(l, -1, 0, LVIS_SELECTED); ListView_SetItemState(l, r, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); ListView_EnsureVisible(l, r, FALSE); }
void sortArrow(HWND l, int col, bool desc) {
    HWND h = ListView_GetHeader(l);
    for (int i = 0, n = Header_GetItemCount(h); i < n; ++i) { HDITEMW d{}; d.mask = HDI_FORMAT; Header_GetItem(h, i, &d); d.fmt = (d.fmt & ~(HDF_SORTUP | HDF_SORTDOWN)) | (i != col ? 0 : desc ? HDF_SORTDOWN : HDF_SORTUP); Header_SetItem(h, i, &d); }
}
void giveText(NMLVDISPINFOW* d, const std::wstring& s) { if (d->item.mask & LVIF_TEXT) wcsncpy_s(d->item.pszText, (size_t)d->item.cchTextMax, s.c_str(), _TRUNCATE); }
std::optional<Hotkey> parseHotkey(std::wstring_view text) {
    Hotkey k;
    for (auto& raw : split(text, L'+')) {
        auto p = lower(trim(raw)); if (p.empty()) return {};
        if (p == L"ctrl") k.modifiers |= MOD_CONTROL; else if (p == L"alt") k.modifiers |= MOD_ALT; else if (p == L"shift") k.modifiers |= MOD_SHIFT; else if (p == L"win") k.modifiers |= MOD_WIN;
        else if (k.vk) return {};
        else if (p.size() == 1 && ((p[0] >= L'a' && p[0] <= L'z') || (p[0] >= L'0' && p[0] <= L'9'))) k.vk = (UINT)towupper(p[0]);
        else if (p == L"space") k.vk = VK_SPACE;
        else if (p[0] == L'f' && p.size() <= 3) { int n = _wtoi(p.c_str() + 1); if (n < 1 || n > 24) return {}; k.vk = (UINT)(VK_F1 + n - 1); }
        else return {};
    }
    if (!k.vk || !(k.modifiers & (MOD_CONTROL | MOD_ALT | MOD_WIN))) return {};
    return k;
}
int menu(HWND owner, POINT at, const std::vector<std::pair<int, std::wstring>>& items, const std::vector<int>& on, const std::vector<int>& off) {
    HMENU m = CreatePopupMenu();
    for (auto& [id, t] : items) {
        if (t.empty()) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); continue; }
        UINT f = MF_STRING | (std::ranges::find(on, id) != on.end() ? MF_CHECKED : 0u) | (std::ranges::find(off, id) != off.end() ? MF_GRAYED : 0u);
        AppendMenuW(m, f, (UINT_PTR)id, t.c_str());
    }
    SetForegroundWindow(owner);   // otherwise a menu opened from a background window does not close on an outside click
    int r = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0); DestroyMenu(m);
    return r;
}

bool preTranslate(MSG& m) {
    HWND top = GetAncestor(m.hwnd, GA_ROOT);
    wchar_t cls[32]{}; if (!top || !GetClassNameW(top, cls, 32) || wcscmp(cls, kClass)) return false;
    auto* w = reinterpret_cast<Window*>(GetWindowLongPtrW(top, GWLP_USERDATA));
    if (w && (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) && w->key((UINT)m.wParam)) return true;
    return IsDialogMessageW(top, &m);   // Tab, arrows and mnemonics between controls
}
int loop() {
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) if (!preTranslate(m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return (int)m.wParam;
}
int runApp(const std::wstring& program, const std::function<bool()>& open, const std::function<void()>& close) {
    if (!startProgram(program)) return 2;
    if (FAILED(OleInitialize(nullptr))) return 3;
    INITCOMMONCONTROLSEX c{sizeof c, ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_DATE_CLASSES}; InitCommonControlsEx(&c);
    int r = open() ? loop() : 1;
    if (close) close();
    releaseDrawing(); OleUninitialize();
    logInfo(L"{} ended", program);
    return r;
}
}
