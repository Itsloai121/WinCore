#include "screen.h"
#include <shellapi.h>
#include <algorithm>
namespace wc::bar {
static APPBARDATA data(HWND h) { APPBARDATA d{sizeof d}; d.hWnd = h; d.uCallbackMessage = kBarMessage; return d; }
bool reserve(HWND h) { auto d = data(h); return FindWindowW(L"Shell_TrayWnd", nullptr) && SHAppBarMessage(ABM_NEW, &d); }
RECT settle(HWND h, const RECT& m, Edge e, int t, bool reserved) {
    auto strip = stripAt(m, e, t); if (!reserved) return strip;
    auto d = data(h); d.uEdge = (UINT)e; d.rc = strip; SHAppBarMessage(ABM_QUERYPOS, &d);   // Windows moves it away from its own taskbar and other bars
    switch (e) { case Edge::Left: d.rc.right = d.rc.left + t; break; case Edge::Top: d.rc.bottom = d.rc.top + t; break; case Edge::Right: d.rc.left = d.rc.right - t; break; case Edge::Bottom: d.rc.top = d.rc.bottom - t; break; }
    SHAppBarMessage(ABM_SETPOS, &d); return d.rc;
}
void release(HWND h) { auto d = data(h); SHAppBarMessage(ABM_REMOVE, &d); }
void repair() {
    HWND h = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr); if (!h) return;
    if (reserve(h)) { auto all = monitors(); if (!all.empty()) settle(h, all[0].area, Edge::Top, 1, true); release(h); }   // Windows drops dead bars when it arranges the others again
    DestroyWindow(h);
}
std::vector<Monitor> monitors() {
    std::vector<Monitor> v; EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM l) -> BOOL { MONITORINFO i{sizeof i}; if (GetMonitorInfoW(m, &i)) reinterpret_cast<std::vector<Monitor>*>(l)->push_back({m, i.rcMonitor, (i.dwFlags & MONITORINFOF_PRIMARY) != 0}); return TRUE; }, (LPARAM)&v);
    std::ranges::stable_sort(v, [](auto& a, auto& b) { return a.primary && !b.primary; }); return v;
}
}
