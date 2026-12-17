// Search popup: files, apps, Windows settings, sums and running programs in one box.
//   wincore-search --background        waits for the hotkey and keeps the index current
//   wincore-search [--query text] [--pin]   opens the box now; --pin keeps it open when it loses focus
#include "core/fs.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/search/calc.h"
#include "engine/search/catalog.h"
#include "engine/search/service.h"
#include "ui/window.h"
#include <shellapi.h>
#include <shlobj.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <algorithm>
using namespace wc;
using namespace wc::search;

static UINT showMessage() { static const UINT m = RegisterWindowMessageW(L"WinCore.ShowSearch"); return m; }

struct Row {
    enum Kind { Sum, AppRow, SettingRow, ProgramRow, File } kind;
    std::wstring title, detail, target; bool folder = false; DWORD pid = 0;
};

class SearchWindow : public ui::Window {
    Service service_; PipeServer pipe_; uint64_t fingerprint_ = 0;
    HWND edit_ = nullptr, list_ = nullptr; HFONT big_ = nullptr; ui::Canvas rowCanvas_;
    std::vector<Row> rows_; std::vector<App> apps_; ULONGLONG appsAt_ = 0; bool appsLoading_ = false;
    std::atomic<uint64_t> ticket_{0}; uint64_t total_ = 0; std::wstring problem_;
    std::jthread finder_; std::unordered_map<std::wstring, HICON> fileIcons_; std::unordered_map<std::wstring, HBITMAP> appIcons_;
    bool background_, pin_, hotkeyOk_ = true; std::wstring hotkeyText_;
    static constexpr float kRow = 46, kTop = 62, kFoot = 32;
public:
    SearchWindow(bool background, bool pin) : background_(background), pin_(pin) {}
    ~SearchWindow() override {
        ++ticket_; if (finder_.joinable()) finder_.join();
        pipe_.stop(); service_.stop(); DeleteObject(big_);
        for (auto& [k, i] : fileIcons_) DestroyIcon(i);
        for (auto& [k, b] : appIcons_) DeleteObject(b);
    }
    bool open() {
        if (!create(L"WinCore Search", WS_POPUP | WS_CLIPCHILDREN, WS_EX_TOOLWINDOW | WS_EX_TOPMOST, 700, 520)) return false;
        ownBackground_ = true; backColor(); applyLook();
        DWORD round = 2 /* DWMWCP_ROUND */; DwmSetWindowAttributeSafe(33 /* DWMWA_WINDOW_CORNER_PREFERENCE, Windows 11 */, round);
        edit_ = edit(1, L"Search files, apps and settings, or type a sum");
        list_ = CreateWindowExW(0, L"LISTBOX", L"Results", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 0, 0, 10, 10, h_, (HMENU)2, GetModuleHandleW(nullptr), nullptr);
        fonts(); applyLook(); backColor(); layout(); configure(true);
        service_.onChange([d = dispatcher(), this] { d->post([this] { if (IsWindowVisible(h_)) { if (total_ == 0) search(); repaint(); } }); });
        if (auto r = pipe_.start([this](const Json& q) { return answerQuery(service_, q); }); !r) logWarn(L"Search connection: {}", r.error().text());
        search();
        return true;
    }
    void popup(const std::wstring& query = {}) {
        POINT p; GetCursorPos(&p); MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
        RECT r; GetWindowRect(h_, &r); int w = r.right - r.left, x = (mi.rcWork.left + mi.rcWork.right - w) / 2, y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top) / 6;
        SetWindowPos(h_, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE);
        SetWindowTextW(edit_, query.c_str()); loadApps();
        ShowWindow(h_, SW_SHOW); SetForegroundWindow(h_); SetFocus(edit_); Edit_SetSel(edit_, 0, -1); search();
    }
private:
    void DwmSetWindowAttributeSafe(DWORD a, DWORD v);
    void backColor() { Window::background_ = colors_.control; if (list_) SetWindowTheme(list_, colors_.dark && !colors_.contrast ? L"DarkMode_Explorer" : L"Explorer", nullptr); }
    void fonts() { DeleteObject(big_); LOGFONTW f{}; f.lfHeight = -px(19); f.lfQuality = CLEARTYPE_QUALITY; wcscpy_s(f.lfFaceName, L"Segoe UI"); big_ = CreateFontIndirectW(&f); SendMessageW(edit_, WM_SETFONT, (WPARAM)big_, TRUE); SendMessageW(list_, LB_SETITEMHEIGHT, 0, px(kRow)); }
    void configure(bool first) {
        auto c = Config::load();
        auto rules = Rules::make(c.list(L"search.folders"), c.list(L"search.exclude"), c.on(L"search.includeHidden"));
        if (first || rules.fingerprint() != fingerprint_) { fingerprint_ = rules.fingerprint(); service_.start(std::move(rules), join(dataDir(), L"search.idx")); }
        service_.pause(c.on(L"game.active") && c.on(L"game.pauseIndexing"));
        if (background_ && !c.on(L"search.enabled")) { DestroyWindow(h_); return; }
        if (background_ && c.str(L"search.hotkey") != hotkeyText_) {
            hotkeyText_ = c.str(L"search.hotkey"); UnregisterHotKey(h_, 1);
            auto k = ui::parseHotkey(hotkeyText_);
            hotkeyOk_ = k && RegisterHotKey(h_, 1, k->modifiers | MOD_NOREPEAT, k->vk);
            if (!hotkeyOk_) logWarn(L"The hotkey {} is in use by another program or not valid", hotkeyText_);
        }
    }
    void settingsChanged() override { backColor(); repaint(); InvalidateRect(list_, nullptr, TRUE); configure(false); }
    void hide() { if (pin_) return; ShowWindow(h_, SW_HIDE); ++ticket_; if (!background_) DestroyWindow(h_); }

    void loadApps() {
        if (appsLoading_ || (appsAt_ && GetTickCount64() - appsAt_ < 10 * 60 * 1000)) return;
        appsLoading_ = true;
        std::thread([this, d = dispatcher()] {
            (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); auto a = installedApps(); CoUninitialize();
            d->post([this, a = std::move(a)]() mutable { apps_ = std::move(a); appsAt_ = GetTickCount64(); appsLoading_ = false; search(); });
        }).detach();
    }
    // Quick answers appear at once; files are looked up on another thread and added when ready.
    void search() {
        auto text = trim(ui::textOf(edit_)); uint64_t mine = ++ticket_;
        std::vector<Row> quick; auto low = lower(text);
        bool ending = low.starts_with(L"end ") || low.starts_with(L"kill ");
        if (ending) {
            auto want = trim(low.substr(low.find(L' ')));
            auto all = runningPrograms(); std::ranges::sort(all, std::greater{}, &Program::memory);
            for (auto& p : all) if (!want.empty() && matchScore(p.name, want) && quick.size() < 20)
                quick.push_back({Row::ProgramRow, L"End " + p.name, std::format(L"Process {}  ·  {}", p.pid, formatBytes(p.memory)), p.path, false, p.pid});
        } else if (!text.empty()) {
            if (looksLikeMath(text)) if (auto v = calculate(text)) quick.push_back({Row::Sum, formatNumber(*v), L"Press Enter to copy the result", formatNumber(*v)});
            for (auto* a : findApps(apps_, text, 4)) quick.push_back({Row::AppRow, a->name, L"App", a->id});
            for (auto* s : findSettings(text, quick.empty() ? 5 : 3)) quick.push_back({Row::SettingRow, s->name, L"Windows settings", s->uri});
        }
        auto q = parse(text); problem_ = q.problem;
        if (ending || q.empty()) { total_ = 0; fill(std::move(quick)); return; }
        int max = Config::load().num(L"search.maxResults");
        if (finder_.joinable()) finder_.join();   // ends at once: its ticket is out of date
        finder_ = std::jthread([this, mine, max, q = std::move(q), quick = std::move(quick), d = dispatcher()]() mutable {
            auto f = service_.index().find(q, (size_t)max, [&] { return ticket_ != mine; });
            if (f.stopped) return;
            for (auto& h : f.hits) quick.push_back({Row::File, nameOf(h.path), parentOf(h.path) + (h.folder ? L"" : L"   ·   " + formatBytes(h.size)), h.path, h.folder});
            d->post([this, mine, total = f.total, rows = std::move(quick)]() mutable { if (ticket_ == mine) { total_ = total; fill(std::move(rows)); } });
        });
    }
    void fill(std::vector<Row> rows) {
        rows_ = std::move(rows);
        SendMessageW(list_, WM_SETREDRAW, FALSE, 0); ListBox_ResetContent(list_);
        for (auto& r : rows_) ListBox_AddString(list_, (r.title + L", " + r.detail).c_str());   // what a screen reader says
        ListBox_SetCurSel(list_, rows_.empty() ? -1 : 0);
        SendMessageW(list_, WM_SETREDRAW, TRUE, 0); InvalidateRect(list_, nullptr, TRUE); repaint();
    }
    void copy(const std::wstring& s) {
        if (!OpenClipboard(h_)) return;
        EmptyClipboard();
        if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * 2)) { memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * 2); GlobalUnlock(g); if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g); }
        CloseClipboard();
    }
    void run(bool location, bool admin) {
        int i = ListBox_GetCurSel(list_);
        if (i < 0 || i >= (int)rows_.size()) return;
        Row r = rows_[(size_t)i]; Status s;
        if (r.kind == Row::ProgramRow) {
            if (auto ok = canEnd(r.pid); !ok) { bool p = std::exchange(pin_, true); ui::tell(h_, L"This program cannot be ended", ok.error().text(), true); pin_ = p; return; }
            bool p = std::exchange(pin_, true);
            auto a = ui::question(h_, r.title + L"?", L"Unsaved work in this program will be lost.", L"End program", {}, true);
            pin_ = p;
            if (a != ui::Answer::First) return;
            s = endProgram(r.pid);
        }
        else if (r.kind == Row::Sum) copy(r.target);
        else if (r.kind == Row::AppRow) s = startApp(r.target);
        else if (r.kind == Row::SettingRow) s = openWithShell(r.target);
        else if (location) {
            auto files = join(exeFolder(), L"wincore-files.exe");
            if (exists(files)) { if (auto p = runProgram(files, {L"--select", r.target}); !p) s = std::unexpected(p.error()); }
            else s = openWithShell(L"explorer.exe", L"/select," + quoteArg(r.target));
        }
        else s = openWithShell(r.target, {}, admin && extOf(r.target) == L"exe" ? L"runas" : nullptr);
        if (!s) { bool p = std::exchange(pin_, true); ui::tell(h_, L"Could not open " + r.title, s.error().text(), true); pin_ = p; return; }
        hide();
    }
    bool key(UINT vk) override {
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0; int n = (int)rows_.size(), i = ListBox_GetCurSel(list_);
        auto go = [&](int k) { if (n) ListBox_SetCurSel(list_, std::clamp(k, 0, n - 1)); repaint(); return true; };
        switch (vk) {
            case VK_ESCAPE: pin_ = false; hide(); return true;
            case VK_RETURN: run(ctrl && !shift, ctrl && shift); return true;
            case VK_DOWN: return go(i + 1);
            case VK_UP: return go(i - 1);
            case VK_NEXT: return go(i + 8);
            case VK_PRIOR: return go(i - 8);
            case 'C': { DWORD a, b; SendMessageW(edit_, EM_GETSEL, (WPARAM)&a, (LPARAM)&b); if (ctrl && a == b && i >= 0 && i < n) { copy(rows_[(size_t)i].target); return true; } return false; }
        }
        return false;
    }
    void command(int id, int code, HWND) override {
        if (id == 1 && code == EN_CHANGE) search();
        if (id == 2 && code == LBN_DBLCLK) run(false, false);
        if (id == 2 && code == LBN_SELCHANGE) SetFocus(edit_);
    }
    void layout() override {
        if (!edit_) return;
        auto c = client(); place(edit_, {54, 18, c.w - 74, 28}); place(list_, {8, kTop, c.w - 16, c.h - kTop - kFoot});
    }
    void paint(ui::Canvas& c) override {
        auto& p = colors(); c.frame({0, 0, c.width(), c.height()}, p.border);
        c.glyph(0xE721, {18, 16, 26, 30}, 18, p.accent); c.line(0, kTop - 5, c.width(), kTop - 5, p.border);
        c.line(0, c.height() - kFoot, c.width(), c.height() - kFoot, p.border);
        ui::Font f; f.size = 11.5f; std::wstring left, right = L"Enter  open      Ctrl+Enter  show in folder      Ctrl+C  copy path";
        if (!problem_.empty()) left = problem_;
        else if (!hotkeyOk_) left = L"The shortcut " + hotkeyText_ + L" is taken by another program";
        else if (service_.scanning()) left = std::format(L"Reading folders…  {} items", formatCount(service_.index().count()));
        else left = total_ ? std::format(L"{} of {} items", formatCount(total_), formatCount(service_.index().count())) : std::format(L"{} items", formatCount(service_.index().count()));
        c.text(left, {16, c.height() - kFoot, 300, kFoot}, f, problem_.empty() && hotkeyOk_ ? p.dim : p.warn);
        f.align = ui::Align::Right; c.text(right, {300, c.height() - kFoot, c.width() - 316, kFoot}, f, p.dim);
    }
    HICON fileIcon(const Row& r) {
        auto ext = r.folder ? std::wstring(L"<folder>") : extOf(r.title); bool own = ext == L"exe" || ext == L"lnk" || ext == L"ico";
        auto& slot = fileIcons_[own ? r.target : ext];
        if (!slot) {
            SHFILEINFOW s{}; UINT fl = SHGFI_ICON | SHGFI_LARGEICON;
            if (own) SHGetFileInfoW(r.target.c_str(), 0, &s, sizeof s, fl);
            if (!s.hIcon) SHGetFileInfoW(r.folder ? L"folder" : (L"file." + ext).c_str(), r.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &s, sizeof s, fl | SHGFI_USEFILEATTRIBUTES);
            slot = s.hIcon;
        }
        return slot;
    }
    HBITMAP appIcon(const std::wstring& id) {
        auto [it, fresh] = appIcons_.try_emplace(id, nullptr);
        if (fresh) { ui::ComPtr<IShellItemImageFactory> f; SIZE s{px(30), px(30)};
            if (SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + id).c_str(), nullptr, IID_PPV_ARGS(&f)))) f->GetImage(s, SIIGBF_ICONONLY, &it->second); }
        return it->second;
    }
    void drawRow(const DRAWITEMSTRUCT& d) {
        if (d.itemID >= rows_.size()) return;
        auto& r = rows_[d.itemID]; auto& p = colors(); auto& c = rowCanvas_; bool on = d.itemState & ODS_SELECTED;
        c.begin(d.rcItem.right - d.rcItem.left, d.rcItem.bottom - d.rcItem.top, scale_, p.control);
        if (on) c.fill({2, 1, c.width() - 4, c.height() - 2}, p.selection, 6);
        ui::Color text = on && p.contrast ? p.onAccent : p.text, dim = on && p.contrast ? p.onAccent : p.dim; ui::Rect pic{14, 8, 30, 30};
        if (r.kind == Row::File) c.icon(fileIcon(r), pic);
        else if (HBITMAP b = r.kind == Row::AppRow ? appIcon(r.target) : nullptr) c.bitmap(b, pic);
        else c.glyph(r.kind == Row::Sum ? 0xE8EF : r.kind == Row::SettingRow ? 0xE713 : r.kind == Row::ProgramRow ? 0xE711 : 0xE71D, pic, 18, r.kind == Row::ProgramRow ? p.danger : p.accent);
        ui::Font t; t.size = r.kind == Row::Sum ? 17.f : 13.5f; t.weight = r.kind == Row::Sum ? 600 : 400; ui::Font s; s.size = 11.5f;
        c.text(r.title, {56, 5, c.width() - 70, 20}, t, text); c.text(r.detail, {56, 24, c.width() - 70, 17}, s, dim);
        c.end(); c.copyTo(d.hDC, d.rcItem.left, d.rcItem.top);
    }
    LRESULT handle(UINT m, WPARAM w, LPARAM l) override {
        if (m == showMessage()) { popup(); return 0; }
        switch (m) {
            case WM_HOTKEY: if (IsWindowVisible(h_)) hide(); else popup(); return 0;
            case WM_ACTIVATE: if (LOWORD(w) == WA_INACTIVE && IsWindowVisible(h_)) hide(); return 0;
            case WM_DRAWITEM: drawRow(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
            case WM_MEASUREITEM: reinterpret_cast<MEASUREITEMSTRUCT*>(l)->itemHeight = (UINT)px(kRow); return TRUE;
            case WM_DPICHANGED: { auto r = Window::handle(m, w, l); fonts(); layout(); return r; }
            case WM_QUERYENDSESSION: return TRUE;
            case WM_ENDSESSION: if (w) service_.stop(); return 0;
            case WM_DESTROY: PostQuitMessage(0); return 0;
        }
        return Window::handle(m, w, l);
    }
};
#include <dwmapi.h>
void SearchWindow::DwmSetWindowAttributeSafe(DWORD a, DWORD v) { DwmSetWindowAttribute(h_, a, &v, sizeof v); }   // older Windows ignores unknown attributes

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    auto args = commandArgs(); bool background = false, pin = false; std::wstring query;
    for (size_t i = 0; i < args.size(); ++i) { if (args[i] == L"--background") background = true; else if (args[i] == L"--pin") pin = true; else if (args[i] == L"--query" && i + 1 < args.size()) query = args[++i]; }
    Handle one(CreateMutexW(nullptr, FALSE, sessionName(L"SearchProgram").c_str()));
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!background) { AllowSetForegroundWindow(ASFW_ANY); SendNotifyMessageW(HWND_BROADCAST, showMessage(), 0, 0); }
        return 0;
    }
    std::unique_ptr<SearchWindow> w;
    return ui::runApp(L"search", [&] { w = std::make_unique<SearchWindow>(background, pin); if (!w->open()) return false; if (!background) w->popup(query); return true; });
}
