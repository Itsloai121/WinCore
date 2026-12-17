#include "tasks.h"
#include "core/fs.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/search/catalog.h"
#include <appmodel.h>
#include <dwmapi.h>
#include <propkey.h>
#include <propsys.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <algorithm>
#include <unordered_set>
namespace wc::bar {
using Microsoft::WRL::ComPtr;
bool belongsOnTaskbar(HWND h) {   // the rules Microsoft documents for taskbar buttons
    if (!IsWindowVisible(h)) return false;
    auto ex = (DWORD)GetWindowLongPtrW(h, GWL_EXSTYLE); bool app = ex & WS_EX_APPWINDOW;
    if (!app && (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))) return false; if (!app && GetWindow(h, GW_OWNER)) return false;
    DWORD cloaked = 0; if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return false;   // on another virtual desktop, or a sleeping app
    wchar_t cls[64]{}; GetClassNameW(h, cls, 64); return wcscmp(cls, L"Progman") && wcscmp(cls, L"Shell_TrayWnd") && GetWindowTextLengthW(h) > 0;
}
static bool inAppsFolder(const std::wstring& id) { ComPtr<IShellItem> i; return SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + id).c_str(), nullptr, IID_PPV_ARGS(&i))); }
std::wstring appOf(HWND h) {
    ComPtr<IPropertyStore> s; std::wstring id; if (SUCCEEDED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(&s)))) { PROPVARIANT v; PropVariantInit(&v); if (SUCCEEDED(s->GetValue(PKEY_AppUserModel_ID, &v)) && v.vt == VT_LPWSTR && v.pwszVal) id = v.pwszVal; PropVariantClear(&v); }
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid); Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)); if (!p) return id;
    if (id.empty()) { wchar_t b[APPLICATION_USER_MODEL_ID_MAX_LENGTH]; UINT32 n = APPLICATION_USER_MODEL_ID_MAX_LENGTH; if (!GetApplicationUserModelId(p.get(), &n, b)) id = b; }
    if (!id.empty() && inAppsFolder(id)) return id;
    wchar_t path[1024]; DWORD n = 1024; return QueryFullProcessImageNameW(p.get(), 0, path, &n) ? path : id;
}
std::vector<AppWindow> Tasks::windows() {
    std::vector<HWND> all; EnumWindows([](HWND h, LPARAM l) -> BOOL { if (belongsOnTaskbar(h)) reinterpret_cast<std::vector<HWND>*>(l)->push_back(h); return TRUE; }, (LPARAM)&all);
    std::unordered_set<HWND> now(all.begin(), all.end()); std::erase_if(known_, [&](auto& k) { return !now.contains(k.first); });
    std::vector<AppWindow> v; for (auto i = all.rbegin(); i != all.rend(); ++i) {   // the newest window is on top, so count from the bottom the first time
        auto [k, fresh] = known_.try_emplace(*i); if (fresh) k->second = {next_++, appOf(*i)};
        wchar_t t[300]{}; GetWindowTextW(*i, t, 300); v.push_back({*i, t, k->second.app, IsIconic(*i) != 0, MonitorFromWindow(*i, MONITOR_DEFAULTTONEAREST)});
    }
    std::ranges::sort(v, {}, [&](auto& w) { return known_[w.hwnd].order; }); return v;
}
std::vector<Group> group(const std::vector<std::wstring>& pinned, const std::vector<AppWindow>& windows, bool together) {
    std::vector<Group> v; for (auto& p : pinned) if (std::ranges::none_of(v, [&](auto& g) { return iequals(g.app, p); })) v.push_back({p, true, {}});
    for (auto& w : windows) {
        auto g = std::ranges::find_if(v, [&](auto& x) { return iequals(x.app, w.app) && !w.app.empty(); });
        if (together && g != v.end()) { g->windows.push_back(w); continue; }
        if (g != v.end()) { if (g->pinned && g->windows.empty()) { g->windows.push_back(w); continue; } auto last = g; while (last != v.end() && iequals(last->app, w.app)) ++last; v.insert(last, {w.app, false, {w}}); continue; }   // next to its brothers
        v.push_back({w.app, false, {w}});
    }
    return v;
}
std::wstring appName(const std::wstring& app) {
    if (app.empty()) return L"Program"; ComPtr<IShellItem> i; ComMem n; bool file = app.size() > 2 && app[1] == L':';
    if (SUCCEEDED(SHCreateItemFromParsingName(file ? app.c_str() : (L"shell:AppsFolder\\" + app).c_str(), nullptr, IID_PPV_ARGS(&i)))) {
        if (file) { ComPtr<IShellItem2> t; ComMem d; if (SUCCEEDED(i.As(&t)) && SUCCEEDED(t->GetString(PKEY_FileDescription, d.put())) && d.get() && *d.get()) return d.get(); }
        if (SUCCEEDED(i->GetDisplayName(SIGDN_NORMALDISPLAY, n.put()))) return n.get();
    }
    return nameOf(app);
}
Status launch(const std::wstring& app) { return app.size() > 2 && app[1] == L':' ? openWithShell(app) : search::startApp(app); }
void bringUp(HWND h) { if (IsIconic(h)) ShowWindowAsync(h, SW_RESTORE); SetForegroundWindow(h); }
void minimize(HWND h) { PostMessageW(h, WM_SYSCOMMAND, SC_MINIMIZE, 0); }
void close(HWND h) { PostMessageW(h, WM_SYSCOMMAND, SC_CLOSE, 0); }
}
