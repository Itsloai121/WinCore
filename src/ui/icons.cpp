#include "icons.h"
#include "core/fs.h"
#include <commoncontrols.h>
#include <shellapi.h>
#include <shlobj.h>
namespace wc::ui {
Icons::Icons(std::shared_ptr<Dispatcher> w, std::function<void()> ready) : window_(std::move(w)), ready_(std::move(ready)), thread_([this] { run(); }) {}
Icons::~Icons() {
    { std::scoped_lock l(m_); stop_ = true; } cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    clear();
}
void Icons::clear() { for (auto& [k, v] : done_) { if (v.icon) DestroyIcon(v.icon); if (v.bitmap) DeleteObject(v.bitmap); } done_.clear(); ++generation_; }
const Icons::Loaded& Icons::get(Job j) {
    if (done_.size() > 2000) clear();   // Windows allows a program 10,000 icons and pictures
    auto [it, fresh] = done_.try_emplace(j.key);
    if (fresh) { { std::scoped_lock l(m_); jobs_.push_front(std::move(j)); } cv_.notify_one(); }   // newest first: that is what is on screen
    return it->second;
}
const Icons::Loaded& Icons::type(const std::wstring& path, bool folder) {
    auto ext = folder ? std::wstring(L"/") : extOf(path); bool own = ext == L"exe" || ext == L"lnk" || ext == L"ico" || ext == L"url";
    return get({(own ? L"f" + path : L"t" + ext), own ? path : folder ? L"folder" : L"file." + ext, own ? 1 : 0, 0, folder});
}
HICON Icons::file(const std::wstring& p, bool folder) { return type(p, folder).icon; }
int Icons::systemIndex(const std::wstring& p, bool folder) {
    if (int k = type(p, folder).index; k >= 0) return k;
    // The first icon of its kind can take Windows seconds. Until then: a plain page or folder, as in Explorer. Asking for these needs no file.
    static const auto plain = [](bool f) { SHFILEINFOW s{}; return SHGetFileInfoW(f ? L"folder" : L"file", f ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &s, sizeof s, SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES | SHGFI_SMALLICON) ? s.iIcon : -1; };
    static const int page = plain(false), box = plain(true); return folder ? box : page;
}
int Icons::placeIndex(const std::wstring& p) { return get({L"l" + p, p.empty() ? L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}" : p, 4, 0, true}).index; }
HBITMAP Icons::app(const std::wstring& id, int px) { return get({L"a" + std::to_wstring(px) + id, id.size() > 2 && id[1] == L':' ? id : L"shell:AppsFolder\\" + id, 2, px}).bitmap; }
HBITMAP Icons::thumbnail(const std::wstring& p, int px) { return get({L"p" + std::to_wstring(px) + p, p, 3, px}).bitmap; }
HIMAGELIST Icons::systemImages(bool large) {
    SHFILEINFOW s{};
    return (HIMAGELIST)SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &s, sizeof s, SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES | (large ? SHGFI_LARGEICON : SHGFI_SMALLICON));
}
void Icons::run() {
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    for (;;) {
        Job j;
        { std::unique_lock l(m_); cv_.wait(l, [&] { return stop_ || !jobs_.empty(); }); if (stop_) break; j = std::move(jobs_.front()); jobs_.pop_front(); }
        Loaded r;
        if (j.kind < 2) {
            SHFILEINFOW s{}; DWORD a = j.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL; UINT fl = SHGFI_ICON | SHGFI_LARGEICON | SHGFI_SYSICONINDEX;
            if (j.kind == 1) SHGetFileInfoW(j.path.c_str(), a, &s, sizeof s, fl);
            if (!s.hIcon) SHGetFileInfoW(nameOf(j.path).c_str(), a, &s, sizeof s, fl | SHGFI_USEFILEATTRIBUTES);
            r.icon = s.hIcon; r.index = s.hIcon ? s.iIcon : -1;
        } else if (j.kind == 4) {
            SHFILEINFOW s{}; PIDLIST_ABSOLUTE id = nullptr;
            if (SUCCEEDED(SHParseDisplayName(j.path.c_str(), nullptr, &id, 0, nullptr)) && SHGetFileInfoW((PCWSTR)id, 0, &s, sizeof s, SHGFI_PIDL | SHGFI_SYSICONINDEX | SHGFI_SMALLICON)) r.index = s.iIcon;
            CoTaskMemFree(id);
        } else {
            ComPtr<IShellItemImageFactory> f; SIZE z{j.px, j.px};
            if (SUCCEEDED(SHCreateItemFromParsingName(j.path.c_str(), nullptr, IID_PPV_ARGS(&f)))) f->GetImage(z, j.kind == 2 ? SIIGBF_ICONONLY : SIIGBF_RESIZETOFIT, &r.bitmap);
        }
        window_->post([this, key = std::move(j.key), r] { auto& d = done_[key]; d = r; ready_(); });
    }
    CoUninitialize();
}

static LRESULT CALLBACK smoothProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_ERASEBKGND && !w) return 1;
    if (m == WM_ERASEBKGND && GetPropW(h, L"WinCore.Smooth")) return 1;
    if (m == WM_PAINT && !w) {
        PAINTSTRUCT p; HDC dc = BeginPaint(h, &p); RECT r; GetClientRect(h, &r);
        HDC mem = CreateCompatibleDC(dc); HBITMAP b = CreateCompatibleBitmap(dc, std::max(1L, r.right), std::max(1L, r.bottom)); HGDIOBJ old = SelectObject(mem, b);
        RemovePropW(h, L"WinCore.Smooth");
        HBRUSH back = (HBRUSH)SendMessageW(GetParent(h), WM_CTLCOLORLISTBOX, (WPARAM)mem, (LPARAM)h); FillRect(mem, &r, back);
        DefSubclassProc(h, WM_PRINTCLIENT, (WPARAM)mem, PRF_CLIENT);
        SetPropW(h, L"WinCore.Smooth", (HANDLE)1);
        BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old); DeleteObject(b); DeleteDC(mem); EndPaint(h, &p);
        return 0;
    }
    if (m == WM_NCDESTROY) { RemovePropW(h, L"WinCore.Smooth"); RemoveWindowSubclass(h, smoothProc, 2); }
    return DefSubclassProc(h, m, w, l);
}
void paintWithoutFlicker(HWND c) { SetPropW(c, L"WinCore.Smooth", (HANDLE)1); SetWindowSubclass(c, smoothProc, 2, 0); }
}
