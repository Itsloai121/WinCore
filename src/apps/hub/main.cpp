// WinCore's control center: switches, settings, themes, recovery, updates, and the icon next to the clock.
//   wincore [--background] [--page home|bar|search|general|recovery|updates] [--safe-mode] [--pin]
//   wincore --restore | --uninstall
// The bar and the background search are separate programs. This one starts them and starts them again after a crash.
#include "core/fs.h"
#include "core/journal.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/bar/theme.h"
#include "engine/hub/recovery.h"
#include "engine/hub/supervisor.h"
#include "engine/monitor/game.h"
#include "engine/setup/setup.h"
#include "ui/window.h"
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <span>
#include <thread>
using namespace wc;
using ui::Rect;
using Part = hub::Supervisor::State;

static UINT showMessage() { static const UINT m = RegisterWindowMessageW(L"WinCore.ShowHub"); return m; }
static constexpr const wchar_t* kPages[] = {L"home", L"bar", L"search", L"general", L"recovery", L"updates"};
static constexpr int kPageCount = 6;
struct Choice { const wchar_t *key, *name; };
static constexpr Choice kWidgets[] = {{L"cpu", L"Processor"}, {L"memory", L"Memory"}, {L"volume", L"Volume"}, {L"battery", L"Battery"}, {L"clock", L"Clock"}};
static constexpr Choice kButtons[] = {{L"start", L"Start button"}, {L"search", L"Search button"}, {L"files", L"Files button"}};
static constexpr Choice kEdges[] = {{L"top", L"At the top"}, {L"bottom", L"At the bottom"}, {L"left", L"At the left"}, {L"right", L"At the right"}};
static constexpr Choice kLooks[] = {{L"system", L"Same as Windows"}, {L"light", L"Light"}, {L"dark", L"Dark"}};
static constexpr Choice kShapes[] = {{L"round", L"Rounded"}, {L"square", L"Square"}, {L"bevel", L"Raised, like Windows 98"}, {L"glass", L"Glass, like Windows 7"}};
static const wchar_t* nameIn(std::span<const Choice> all, const std::wstring& key) { for (auto& c : all) if (key == c.key) return c.name; return all[0].name; }

class HubWindow : public ui::Window {
    enum Page { Home, Bar, Search, General, Recovery, Updates };
    enum Id {
        Nav = 1, BarOn = 10, BarMore, SearchOn, SearchOpen, OpenFiles, OpenMonitor, OpenDisk, Again, Restore, SafeOff,
        ThemePick = 30, Colours, Shape, ImportTheme, ExportTheme, RemoveTheme, SizeLess, SizeMore, IconLess, IconMore, OpacityLess, OpacityMore, EdgePick, Labels, Centered, AllScreens, HideTaskbar, Seconds,
        Widgets = 50, Buttons = 60, SearchKey = 70, SearchKeySet, Hidden, Folders, AddFolder, RemoveFolder, Excludes, ExcludeText, AddExclude, RemoveExclude,
        Look = 90, WithWindows, RestoreKey, RestoreKeySet, Changes = 100, UndoOne, UndoAll, Backups, UseBackup, SafeOn, Report, Logs, Defaults,
        Install = 120, UpdateFile, GoBack, Remove, OpenHub = 200, Quit
    };
    static constexpr float kSide = 176, kLeft = kSide + 26;
    Config config_; hub::Supervisor parts_; std::wstring restoreKey_, status_, keyProblem_, older_; std::jthread job_; UINT explorer_ = RegisterWindowMessageW(L"TaskbarCreated");
    bool safe_, autoSafe_, pin_, built_ = false, busy_ = false, trayOn_ = false, saidHidden_ = false, badStatus_ = false, installed_ = false, canGoBack_ = false, canInstall_ = false; int page_;
    HWND nav_[kPageCount]{}; std::vector<HWND> on_[kPageCount]; std::unordered_map<int, HWND> c_;
    bar::Theme theme_; std::vector<journal::Change> changes_; std::vector<std::wstring> backups_, folders_, excludes_; std::vector<hub::CompatCheck> checks_;
public:
    HubWindow(int page, bool safe, bool autoSafe, bool pin) : config_(Config::load()), parts_(hub::standardParts(), [d = dispatcher(), this] { d->post([this] { parts_.check(); refresh(); }); }), safe_(safe), autoSafe_(autoSafe), pin_(pin), page_(page) {}
    ~HubWindow() override { if (job_.joinable()) job_.join(); tray(false); }
    bool open(bool hidden) {
        if (!create(L"WinCore", WS_OVERLAPPEDWINDOW, 0, 900, 660)) return false;
        tray(true); if (game::endIfForgotten()) status_ = L"Game Mode was still on from before the last restart. Everything was put back.";
        SetTimer(h_, 1, 30000, nullptr); settingsChanged(); if (!hidden) popup(page_); return true;
    }
private:
    // ------------------------------------------------------------ parts and tray
    bool needed() const { return !safe_ && (config_.on(L"bar.enabled") || config_.on(L"search.enabled") || game::active()); }
    void tray(bool on) {
        NOTIFYICONDATAW n{sizeof n}; n.hWnd = h_; n.uID = 1; if (!on) { if (trayOn_) Shell_NotifyIconW(NIM_DELETE, &n); trayOn_ = false; return; }
        UINT dpi = GetDpiForWindow(h_); Icon icon((HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetricsForDpi(SM_CXSMICON, dpi), GetSystemMetricsForDpi(SM_CYSMICON, dpi), 0));
        n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP; n.uCallbackMessage = WM_APP + 60; n.hIcon = icon.get(); wcscpy_s(n.szTip, safe_ ? L"WinCore (Safe Mode)" : L"WinCore");
        trayOn_ = Shell_NotifyIconW(NIM_ADD, &n); n.uVersion = NOTIFYICON_VERSION_4; if (trayOn_) Shell_NotifyIconW(NIM_SETVERSION, &n);
    }
    void note(const wchar_t* title, const std::wstring& text) const { if (!trayOn_) return; NOTIFYICONDATAW n{sizeof n}; n.hWnd = h_; n.uID = 1; n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_RESPECT_QUIET_TIME; wcsncpy_s(n.szInfoTitle, title, _TRUNCATE); wcsncpy_s(n.szInfo, text.c_str(), _TRUNCATE); Shell_NotifyIconW(NIM_MODIFY, &n); }
    void trayMenu(POINT at) {
        std::vector<int> on; if (config_.on(L"bar.enabled")) on.push_back(BarOn); if (config_.on(L"search.enabled")) on.push_back(SearchOn);
        int k = ui::menu(h_, at, {{OpenHub, L"Open WinCore"}, {0, L""}, {OpenFiles, L"Files"}, {SearchOpen, L"Search"}, {OpenMonitor, L"Monitor"}, {OpenDisk, L"Disk Space"}, {0, L""}, {BarOn, L"Bar"}, {SearchOn, L"Search shortcut"}, {0, L""}, {Restore, L"Restore Windows desktop"}, {Quit, L"Quit WinCore"}}, on, safe_ ? std::vector<int>{BarOn, SearchOn} : std::vector<int>{});
        if (k) command(k, BN_CLICKED, nullptr);
    }
    void popup(int page) { build(); choose(page); if (IsIconic(h_)) ShowWindow(h_, SW_RESTORE); appear(pin_); }
    void leave() { parts_.stopAll(4000); hub::startWentWell(); PostQuitMessage(0); }
    void quitAsked() override { leave(); }

    // ------------------------------------------------------------ small helpers
    void say(const std::wstring& s, bool bad = false) { status_ = s; badStatus_ = bad; repaint(); }
    void done(const Status& r, const std::wstring& good = {}) { if (!r) say(r.error().text(), true); else if (!good.empty()) say(good); }
    void set(std::wstring_view path, Json v) { done(Config::set(path, std::move(v))); }
    void start(const wchar_t* program) { if (auto r = runProgram(join(exeFolder(), program), {}); !r) say(r.error().text(), true); }
    // Slow work runs on its own thread; the function it returns runs on the window's thread afterwards.
    using After = std::function<void()>;
    void work(const std::wstring& text, std::function<After()> f) {
        if (busy_) return; if (job_.joinable()) job_.join(); busy_ = true; say(text); enable();
        job_ = std::jthread([this, d = dispatcher(), f = std::move(f)] { (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); auto after = f(); CoUninitialize(); d->post([this, after] { busy_ = false; after(); refresh(); }); });
    }
    void restore(bool everything = false) {
        work(L"Restoring the Windows desktop…", [this, everything]() -> After {
            auto r = hub::restoreDesktop(); std::wstring t; if (everything) if (auto u = journal::undo(); u.restored || u.failed || u.leftAlone) { r.done.push_back(undoText(u)); r.notes.insert(r.notes.end(), u.notes.begin(), u.notes.end()); }
            for (auto* v : {&r.done, &r.notes}) for (auto& s : *v) t += (t.empty() ? L"" : L". ") + s;
            return [this, t, bad = !r.notes.empty()] { say(t, bad); note(L"Windows desktop restored", t); }; });
    }
    static std::wstring undoText(const journal::Undone& u) { auto t = std::format(L"{} put back", u.restored); if (u.leftAlone) t += std::format(L", {} left alone because something else changed them since", u.leftAlone); if (u.failed) t += std::format(L", {} failed", u.failed); return t; }

    // ------------------------------------------------------------ controls
    void put(Page p, int id, HWND h) { c_[id] = h; on_[p].push_back(h); ShowWindow(h, SW_HIDE); }
    void build() {   // only when the window is first shown, so a WinCore that waits in the background stays small
        if (built_) return; built_ = true; using B = ui::Button;
        static const struct { const wchar_t* t; wchar_t g; } names[] = {{L"Home", 0xE80F}, {L"Bar", 0xE90E}, {L"Search", 0xE721}, {L"General", 0xE713}, {L"Recovery", 0xE777}, {L"Updates", 0xE895}};
        for (int i = 0; i < kPageCount; ++i) nav_[i] = button(Nav + i, names[i].t, B::Tab, names[i].g);
        auto b = [&](Page p, int id, const wchar_t* t, B k = B::Normal, wchar_t g = 0, const wchar_t* tip = nullptr) { put(p, id, button(id, t, k, g, tip)); };
        auto l = [&](Page p, int id, DWORD style, std::initializer_list<std::pair<const wchar_t*, float>> columns) { put(p, id, list(id, LVS_SINGLESEL | style, columns)); };
        b(Home, BarOn, L"Bar", B::Toggle); b(Home, BarMore, L"Customize"); b(Home, SearchOn, L"Search shortcut", B::Toggle); for (int id : {SearchOpen, OpenFiles, OpenMonitor, OpenDisk}) b(Home, id, L"Open");
        b(Home, Again, L"Try again", B::Accent); b(Home, Restore, L"Restore Windows desktop", B::Normal, 0xE72C); b(Home, SafeOff, L"Leave Safe Mode", B::Accent);

        b(Bar, ThemePick, L"", B::Normal, 0xE70D); b(Bar, Colours, L"Colors…"); b(Bar, Shape, L"Shape…"); b(Bar, ImportTheme, L"Import…"); b(Bar, ExportTheme, L"Export…"); b(Bar, RemoveTheme, L"Delete");
        b(Bar, EdgePick, L"", B::Normal, 0xE70D); b(Bar, SizeLess, L"Thinner", B::Flat, 0xE738); b(Bar, SizeMore, L"Thicker", B::Flat, 0xE710); b(Bar, IconLess, L"Smaller icons", B::Flat, 0xE738); b(Bar, IconMore, L"Bigger icons", B::Flat, 0xE710); b(Bar, OpacityLess, L"More transparent", B::Flat, 0xE738); b(Bar, OpacityMore, L"Less transparent", B::Flat, 0xE710);
        b(Bar, Labels, L"Show window titles", B::Toggle); b(Bar, Centered, L"Center the buttons", B::Toggle); b(Bar, AllScreens, L"On every monitor", B::Toggle); b(Bar, HideTaskbar, L"Auto-hide Windows' taskbar", B::Toggle, 0, L"Uses Windows' own setting. It is put back when the bar closes"); b(Bar, Seconds, L"Seconds on the clock", B::Toggle);
        for (int i = 0; i < 5; ++i) b(Bar, Widgets + i, kWidgets[i].name, B::Toggle); for (int i = 0; i < 3; ++i) b(Bar, Buttons + i, kButtons[i].name, B::Toggle);

        put(Search, SearchKey, edit(SearchKey, L"Ctrl+Alt+F")); b(Search, SearchKeySet, L"Use"); b(Search, Hidden, L"Include hidden files", B::Toggle); l(Search, Folders, LVS_NOCOLUMNHEADER, {{L"Folder", 200.f}}); b(Search, AddFolder, L"Add…"); b(Search, RemoveFolder, L"Remove");
        l(Search, Excludes, LVS_NOCOLUMNHEADER, {{L"Name", 200.f}}); put(Search, ExcludeText, edit(ExcludeText, L"Folder name or path")); b(Search, AddExclude, L"Add"); b(Search, RemoveExclude, L"Remove");
        b(General, Look, L"", B::Normal, 0xE70D); b(General, WithWindows, L"Start WinCore when you sign in", B::Toggle); put(General, RestoreKey, edit(RestoreKey, L"Ctrl+Alt+Shift+R")); b(General, RestoreKeySet, L"Use");
        l(Recovery, Changes, 0, {{L"Part", 110.f}, {L"Change to Windows", 300.f}}); b(Recovery, UndoOne, L"Undo selected"); b(Recovery, UndoAll, L"Undo all"); l(Recovery, Backups, LVS_NOCOLUMNHEADER, {{L"Saved", 240.f}});
        b(Recovery, UseBackup, L"Use this backup"); b(Recovery, Defaults, L"Reset settings"); b(Recovery, SafeOn, L"Start Safe Mode"); b(Recovery, Report, L"Save report…"); b(Recovery, Logs, L"Open logs");
        b(Updates, Install, L"Install WinCore", B::Accent); b(Updates, UpdateFile, L"Install an update from a file…"); b(Updates, GoBack, L"Go back one version"); b(Updates, Remove, L"Remove WinCore…", B::Danger);
        for (HWND h : nav_) onPanel(h); for (int id : {BarOn, BarMore, SearchOn, SearchOpen, OpenFiles, OpenMonitor, OpenDisk, Again}) onPanel(c_[id]); applyLook();
    }
    void choose(int p) {
        page_ = p; keyProblem_.clear(); for (int i = 0; i < kPageCount; ++i) { check(nav_[i], i == p); for (HWND h : on_[i]) show(h, i == p); }
        if (p == Updates) { checks_ = hub::compatibility(); auto s = setup::standardPlaces(); installed_ = setup::installed(s); canInstall_ = !setup::runsInstalled(s) && setup::load(exeFolder()).has_value(); auto o = setup::load(s.old()); canGoBack_ = installed_ && o; older_ = o ? o->version : L""; }
        refresh(); layout(); repaint();
    }
    bool gaveUp(const wchar_t* part) const { return parts_.state(part) == Part::GaveUp; }
    void enable() {
        if (!built_) return; auto e = [&](int id, bool on) { EnableWindow(c_[id], on && !busy_); }; auto row = [&](int id) { return !ui::selectedRows(c_[id]).empty(); };
        e(RemoveTheme, !theme_.builtIn); e(UndoAll, !changes_.empty()); e(UndoOne, row(Changes)); e(UseBackup, row(Backups)); e(RemoveFolder, row(Folders)); e(RemoveExclude, row(Excludes)); e(Restore, true); e(BarOn, !safe_); e(SearchOn, !safe_); e(SafeOn, !safe_);
        e(Install, canInstall_); e(UpdateFile, installed_); e(GoBack, canGoBack_); e(Remove, installed_); show(c_[SafeOff], page_ == Home && safe_); show(c_[Again], page_ == Home && !safe_ && (gaveUp(L"bar") || gaveUp(L"search"))); place(c_[Again], {grid().right - 288, cardTop(gaveUp(L"bar") ? 0 : 1) + 14, 104, 34});
    }
    void refresh() {
        if (!built_) return; auto& c = config_; auto flip = [&](int id, const wchar_t* path) { check(c_[id], c.on(path)); };
        flip(BarOn, L"bar.enabled"); flip(SearchOn, L"search.enabled"); flip(Labels, L"bar.labels"); flip(Centered, L"bar.centered"); flip(AllScreens, L"bar.allMonitors"); flip(HideTaskbar, L"bar.hideWindowsTaskbar"); flip(Seconds, L"bar.clockSeconds"); flip(Hidden, L"search.includeHidden"); check(c_[WithWindows], setup::startsWithWindows());
        auto w = c.list(L"bar.widgets"), b = c.list(L"bar.buttons"); for (int i = 0; i < 5; ++i) check(c_[Widgets + i], std::ranges::find(w, kWidgets[i].key) != w.end()); for (int i = 0; i < 3; ++i) check(c_[Buttons + i], std::ranges::find(b, kButtons[i].key) != b.end());
        theme_ = bar::currentTheme(c); ui::setText(c_[ThemePick], theme_.name); ui::setText(c_[EdgePick], nameIn(kEdges, c.str(L"bar.edge"))); ui::setText(c_[Look], nameIn(kLooks, c.str(L"general.appearance")));
        if (GetFocus() != c_[SearchKey]) ui::setText(c_[SearchKey], c.str(L"search.hotkey")); if (GetFocus() != c_[RestoreKey]) ui::setText(c_[RestoreKey], c.str(L"general.restoreHotkey"));
        folders_ = c.list(L"search.folders"); excludes_ = c.list(L"search.exclude"); changes_ = journal::pending(); backups_ = Config::backups();
        ui::setRows(c_[Folders], (int)folders_.size()); ui::setRows(c_[Excludes], (int)excludes_.size()); ui::setRows(c_[Changes], (int)changes_.size()); ui::setRows(c_[Backups], (int)backups_.size()); fitLists(); enable(); repaint();
    }
    void settingsChanged() override {
        config_ = Config::load(); if (!config_.note().empty()) say(config_.note(), true);
        if (!safe_) parts_.apply(config_); game::keepAwake(config_.on(L"game.active") && config_.on(L"game.keepAwake"));
        if (auto k = config_.str(L"general.restoreHotkey"); k != restoreKey_) {
            restoreKey_ = k; UnregisterHotKey(h_, 1); auto p = ui::parseHotkey(k);
            if (!p || !RegisterHotKey(h_, 1, p->modifiers | MOD_NOREPEAT, p->vk)) { logWarn(L"The restore shortcut {} is in use by another program or not valid", k); if (built_) say(L"The shortcut " + k + L" is taken by another program", true); }
        }
        refresh();
    }

    // ------------------------------------------------------------ actions
    int pick(int id, std::span<const Choice> all, const std::wstring& now) {   // -1: nothing chosen
        std::vector<std::pair<int, std::wstring>> m; std::vector<int> on; for (int i = 0; i < (int)all.size(); ++i) { m.push_back({i + 1, all[(size_t)i].name}); if (now == all[(size_t)i].key) on.push_back(i + 1); }
        return ui::menu(h_, below(id), m, on) - 1;
    }
    POINT below(int id) const { RECT r; GetWindowRect(c_.at(id), &r); return {r.left, r.bottom + 2}; }
    void flipIn(const wchar_t* path, std::span<const Choice> all, const wchar_t* key) {   // keeps the standard order
        auto v = config_.list(path); Json a = Json::array(); for (auto& c : all) { bool on = std::ranges::find(v, c.key) != v.end(); if (c.key == key) on = !on; if (on) a.push(c.key); } set(path, std::move(a));
    }
    void editTheme(const std::function<void(bar::Theme&)>& change) {   // built-in themes stay as they are; changing one makes a copy
        auto t = theme_; change(t); t.labels = config_.on(L"bar.labels"); t.centered = config_.on(L"bar.centered"); t.size = config_.num(L"bar.size"); t.iconSize = config_.num(L"bar.iconSize"); bool copy = t.builtIn; t.builtIn = false;
        if (copy) { auto base = L"My " + t.name; t.name = base; auto all = bar::themes(); for (int n = 2; std::ranges::any_of(all, [&](auto& x) { return iequals(x.name, t.name); }); ++n) t.name = std::format(L"{} {}", base, n); }
        if (auto r = bar::saveTheme(t); !r) { say(r.error().text(), true); return; }
        done(bar::applyTheme(t), copy ? std::format(L"Your changes are saved as a new theme, \"{}\"", t.name) : L"");
        if (!copy) PostMessageW(HWND_BROADCAST, settingsChangedMessage(), 0, 0);   // the settings stayed the same, only the theme file is new
    }
    void pickTheme() {
        auto all = bar::themes(); std::vector<std::pair<int, std::wstring>> m; std::vector<int> on; for (size_t i = 0; i < all.size(); ++i) { m.push_back({(int)i + 1, all[i].name}); if (all[i].name == theme_.name) on.push_back((int)i + 1); }
        if (int k = ui::menu(h_, below(ThemePick), m, on)) done(bar::applyTheme(all[(size_t)k - 1]));
    }
    void pickColour() {
        static const struct { const wchar_t* name; uint32_t bar::Theme::* at; } all[] = {{L"Background, first color", &bar::Theme::top}, {L"Background, second color", &bar::Theme::bottom}, {L"Text and symbols", &bar::Theme::text}, {L"Quiet text", &bar::Theme::dim}, {L"Accent", &bar::Theme::accent}, {L"Button under the mouse", &bar::Theme::hover}, {L"Button of the active window", &bar::Theme::active}, {L"Lines", &bar::Theme::line}};
        std::vector<std::pair<int, std::wstring>> m; for (int i = 0; i < 8; ++i) m.push_back({i + 1, all[i].name}); int k = ui::menu(h_, below(Colours), m); if (!k) return;
        auto at = all[k - 1].at; auto now = theme_.*at; static COLORREF mine[16]{}; CHOOSECOLORW c{sizeof c}; c.hwndOwner = h_; c.lpCustColors = mine; c.rgbResult = RGB(now >> 16 & 255, now >> 8 & 255, now & 255); c.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&c)) editTheme([&](bar::Theme& t) { t.*at = (uint32_t)GetRValue(c.rgbResult) << 16 | (uint32_t)GetGValue(c.rgbResult) << 8 | GetBValue(c.rgbResult); });
    }
    void importTheme() { auto f = ui::pickFile(h_, L"Import a theme", L"WinCore theme", L"json"); if (!f) return; auto t = bar::importTheme(*f); if (!t) say(t.error().text(), true); else done(bar::applyTheme(*t), std::format(L"\"{}\" is imported", t->name)); }
    void removeTheme() { if (ui::question(h_, std::format(L"Delete the theme \"{}\"?", theme_.name), L"This cannot be undone. Export it first if you may want it back.", L"Delete", {}, true) != ui::Answer::First) return; done(bar::removeTheme(theme_.name)); done(bar::applyTheme(bar::themes()[0])); }
    void useKey(int field, const wchar_t* path) { auto t = trim(ui::textOf(c_[field])); bool good = ui::parseHotkey(t).has_value(); keyProblem_ = good ? L"" : L"Use Ctrl, Alt or Win together with a letter, number or F key, for example Ctrl+Alt+F"; if (good) { SetFocus(h_); set(path, t); } refresh(); }
    void saveList(const wchar_t* path, const std::vector<std::wstring>& v) { Json a = Json::array(); for (auto& s : v) a.push(s); set(path, std::move(a)); }
    void addTo(const wchar_t* path, std::vector<std::wstring> v, const std::wstring& s) { if (!s.empty() && std::ranges::none_of(v, [&](auto& x) { return iequals(x, s); })) { v.push_back(s); saveList(path, v); } }
    void removeRow(int id, const wchar_t* path, std::vector<std::wstring> v) { auto r = ui::selectedRows(c_[id]); if (r.empty() || (size_t)r[0] >= v.size()) return; v.erase(v.begin() + r[0]); saveList(path, v); }
    // WinCore cannot replace or remove its own running files, so a copy of the command line does it while this window is closed.
    void handOver(std::vector<std::wstring> a) { a.insert(a.end(), {L"--yes", L"--window", L"--wait", std::to_wstring(GetCurrentProcessId())}); if (auto r = setup::runFromCopy(a, false); !r) say(r.error().text(), true); else leave(); }
    void update() {
        auto file = ui::pickFile(h_, L"Choose an update package", L"WinCore update", L"wcupdate"); if (!file) return;
        work(L"Checking the signature…", [this, f = *file]() -> After { auto m = setup::inspectUpdate(f, setup::updateKey()); return [this, f, m] {
            if (!m) { say(m.error().text(), true); return; } if (setup::compareVersions(m->version, kVersion) <= 0) { say(std::format(L"This package has version {}, which is not newer than yours ({})", m->version, kVersion), true); return; }
            say(L"The signature is good."); auto text = std::format(L"You have version {}. The signature is good (key {}).\n\nWinCore closes, installs the update and starts again. If the new version does not work, the old one comes back by itself.", kVersion, setup::fingerprint(setup::updateKey()));
            if (ui::question(h_, std::format(L"Install WinCore {}?", m->version), text, L"Install") == ui::Answer::First) handOver({L"update", f, L"--start"}); }; });
    }
    void remove() {
        auto n = journal::pending().size(); auto first = n ? std::format(L"The bar and Game Mode are switched off, {} change{} to Windows undone", n, n == 1 ? L" is" : L"s are") : std::wstring(L"The bar and Game Mode are switched off");
        auto a = ui::question(h_, L"Remove WinCore?", first + L", and then WinCore's own files are deleted. Nothing else is touched.", L"Remove, keep my settings", L"Remove with settings", true);
        if (a == ui::Answer::First) handOver({L"uninstall"}); if (a == ui::Answer::Second) handOver({L"uninstall", L"--settings"});
    }
    void install() { auto r = runProgram(join(exeFolder(), L"wincore-cli.exe"), {L"install", L"--yes", L"--window", L"--start", L"--wait", std::to_wstring(GetCurrentProcessId())}, CREATE_NO_WINDOW); if (!r) say(r.error().text(), true); else leave(); }
    void saveReport() { auto file = ui::pickFile(h_, L"Save the diagnostic report", L"Text", L"txt", L"WinCore report.txt"); if (file) work(L"Writing the report…", [this, f = *file]() -> After { auto r = writeFileAtomic(f, "\xEF\xBB\xBF" + utf8(hub::report())); return [this, f, r] { done(r, L"Saved to " + f); }; }); }

    void command(int id, int code, HWND) override {
        if (code != BN_CLICKED || (busy_ && id != OpenHub)) return; auto& c = config_; auto flip = [&](const wchar_t* p) { set(p, !c.on(p)); }; auto more = [&](const wchar_t* p, int by) { set(p, c.num(p) + by); };
        if (id >= Nav && id < Nav + kPageCount) { choose(id - Nav); return; } if (id >= Widgets && id < Widgets + 5) { flipIn(L"bar.widgets", kWidgets, kWidgets[id - Widgets].key); return; } if (id >= Buttons && id < Buttons + 3) { flipIn(L"bar.buttons", kButtons, kButtons[id - Buttons].key); return; }
        switch (id) {
            case OpenHub: popup(page_); break; case Quit: leave(); break; case BarMore: choose(Bar); break; case BarOn: flip(L"bar.enabled"); break; case SearchOn: flip(L"search.enabled"); break;
            case SearchOpen: start(L"wincore-search.exe"); break; case OpenFiles: start(L"wincore-files.exe"); break; case OpenMonitor: start(L"wincore-monitor.exe"); break; case OpenDisk: start(L"wincore-disk.exe"); break;
            case Again: parts_.retry(L"bar"); parts_.retry(L"search"); refresh(); break; case Restore: restore(); break; case SafeOff: safe_ = autoSafe_ = false; hub::startWentWell(); say(L"Safe Mode is off."); layout(); settingsChanged(); break;
            case ThemePick: pickTheme(); break; case Colours: pickColour(); break; case Shape: if (int k = pick(Shape, kShapes, theme_.shape); k >= 0) editTheme([&](bar::Theme& t) { t.shape = kShapes[k].key; }); break;
            case ImportTheme: importTheme(); break; case ExportTheme: if (auto f = ui::pickFile(h_, L"Export this theme", L"WinCore theme", L"json", theme_.name + L".json")) done(bar::exportTheme(theme_, *f), L"Saved to " + *f); break; case RemoveTheme: removeTheme(); break;
            case OpacityLess: case OpacityMore: if (int o = std::clamp(theme_.opacity + (id == OpacityMore ? 5 : -5), 30, 100); o != theme_.opacity) editTheme([&](bar::Theme& t) { t.opacity = o; }); break;
            case SizeLess: if (c.num(L"bar.size") > 28) more(L"bar.size", -2); break; case SizeMore: if (c.num(L"bar.size") < 96) more(L"bar.size", 2); break; case IconLess: if (c.num(L"bar.iconSize") > 16) more(L"bar.iconSize", -2); break; case IconMore: if (c.num(L"bar.iconSize") < 64) more(L"bar.iconSize", 2); break;
            case EdgePick: if (int k = pick(EdgePick, kEdges, c.str(L"bar.edge")); k >= 0) set(L"bar.edge", kEdges[k].key); break; case Labels: flip(L"bar.labels"); break; case Centered: flip(L"bar.centered"); break; case AllScreens: flip(L"bar.allMonitors"); break; case HideTaskbar: flip(L"bar.hideWindowsTaskbar"); break; case Seconds: flip(L"bar.clockSeconds"); break;
            case SearchKeySet: useKey(SearchKey, L"search.hotkey"); break; case Hidden: flip(L"search.includeHidden"); break; case AddFolder: if (auto f = ui::pickFolder(h_, L"Search in this folder")) addTo(L"search.folders", folders_, *f); break; case RemoveFolder: removeRow(Folders, L"search.folders", folders_); break;
            case AddExclude: addTo(L"search.exclude", excludes_, trim(ui::textOf(c_[ExcludeText]))); ui::setText(c_[ExcludeText], L""); break; case RemoveExclude: removeRow(Excludes, L"search.exclude", excludes_); break;
            case Look: if (int k = pick(Look, kLooks, c.str(L"general.appearance")); k >= 0) set(L"general.appearance", kLooks[k].key); break; case WithWindows: done(setup::setStartWithWindows(!setup::startsWithWindows())); refresh(); break; case RestoreKeySet: useKey(RestoreKey, L"general.restoreHotkey"); break;
            case UndoOne: if (auto r = ui::selectedRows(c_[Changes]); !r.empty() && (size_t)r[0] < changes_.size()) { auto u = journal::undoOne(changes_[(size_t)r[0]].id); say(undoText(u), u.failed > 0); refresh(); } break;
            case UndoAll: if (ui::question(h_, L"Undo everything?", L"All changes in this list are put back, including startup apps you switched off here.", L"Undo all") == ui::Answer::First) restore(true); break;
            case UseBackup: if (auto r = ui::selectedRows(c_[Backups]); !r.empty() && (size_t)r[0] < backups_.size()) done(Config::restoreBackup(backups_[(size_t)r[0]]), L"The settings from this backup are back. Your last settings became a backup too."); break;
            case Defaults: if (ui::question(h_, L"Reset all settings?", L"Your settings now are kept as a backup in this list.", L"Reset") == ui::Answer::First) done(Config::reset(), L"All settings are back to the beginning."); break;
            case SafeOn: safe_ = true; parts_.stopAll(4000); say(L"The bar and the background search are stopped until you leave Safe Mode."); choose(Home); break; case Report: saveReport(); break; case Logs: (void)makeFolders(logFolder()); done(openWithShell(logFolder())); break;
            case Install: install(); break; case UpdateFile: update(); break; case Remove: remove(); break; case GoBack: if (ui::question(h_, std::format(L"Go back to version {}?", older_), L"WinCore closes and starts again with the earlier version. Your settings stay.", L"Go back") == ui::Answer::First) handOver({L"back", L"--start"}); break;
        }
    }
    static std::wstring partName(const std::wstring& o) { return o == L"bar" ? L"Bar" : o == L"game" ? L"Game Mode" : o == L"startup" ? L"Startup apps" : o == L"autostart" ? L"WinCore" : o; }
    std::optional<LRESULT> notify(NMHDR* n) override {
        if (n->code == LVN_ITEMCHANGED) { enable(); return 0; } if (n->code != LVN_GETDISPINFOW) return {};
        auto* d = reinterpret_cast<NMLVDISPINFOW*>(n); auto i = (size_t)d->item.iItem; auto give = [&](const std::vector<std::wstring>& v) { if (i < v.size()) ui::giveText(d, v[i]); };
        if (n->idFrom == Folders) give(folders_); if (n->idFrom == Excludes) give(excludes_); if (n->idFrom == Changes && i < changes_.size()) ui::giveText(d, d->item.iSubItem ? changes_[i].description : partName(changes_[i].owner));
        if (n->idFrom == Backups && i < backups_.size()) { WIN32_FILE_ATTRIBUTE_DATA a{}; GetFileAttributesExW(backups_[i].c_str(), GetFileExInfoStandard, &a); ui::giveText(d, formatTime(a.ftLastWriteTime)); } return 0;
    }

    // ------------------------------------------------------------ places
    struct Grid { float w, right, col, x2, lists, changes, backups, saved; };   // shared by layout() and paint()
    Grid grid() const { auto c = client(); Grid g{}; g.w = c.w - kLeft - 26; g.right = c.w - 26; g.col = std::min(340.f, (g.w - 30) / 2); g.x2 = kLeft + g.col + 30; g.lists = std::max(80.f, c.h - 350); g.changes = std::max(90.f, (c.h - 320) * .5f); g.backups = 208 + g.changes; g.saved = std::max(60.f, c.h - g.backups - 60); return g; }
    float cardTop(int i) const { return (safe_ ? 112.f : 66.f) + 72.f * (float)i; }
    void fitLists() const { for (int id : {Folders, Excludes, Backups}) stretchColumn(c_.at(id), 0, 100, true); stretchColumn(c_.at(Changes), 1, 200, true); }
    void layout() override {
        if (!built_) return; auto c = client(); auto g = grid(); auto at = [&](int id, Rect b) { place(c_[id], b); }; for (int i = 0; i < kPageCount; ++i) place(nav_[i], {12, 60 + 40.f * i, kSide - 24, 36});
        static const int open[] = {BarMore, SearchOpen, OpenFiles, OpenMonitor, OpenDisk}; for (int i = 0; i < 5; ++i) at(open[i], {g.right - (i < 2 ? 176.f : 116.f), cardTop(i) + 14, 104, 34}); at(BarOn, {g.right - 60, cardTop(0) + 16, 48, 30}); at(SearchOn, {g.right - 60, cardTop(1) + 16, 48, 30});
        at(Restore, {kLeft, c.h - 92, 230, 36}); at(SafeOff, {g.right - 162, 63, 150, 32});

        float x = kLeft; for (auto [id, w] : {std::pair{ThemePick, 190.f}, {Colours, 96.f}, {Shape, 84.f}, {ImportTheme, 84.f}, {ExportTheme, 84.f}, {RemoveTheme, 78.f}}) { at(id, {x, 158, w, 32}); x += w + 8; } at(EdgePick, {kLeft + 100, 206, 160, 32});
        static const int step[] = {SizeLess, SizeMore, IconLess, IconMore, OpacityLess, OpacityMore}; for (int i = 0; i < 3; ++i) { at(step[i * 2], {kLeft + 150, 248 + 36.f * i, 32, 30}); at(step[i * 2 + 1], {kLeft + 228, 248 + 36.f * i, 32, 30}); }
        static const int right[] = {Labels, Centered, AllScreens, HideTaskbar, Seconds}; for (int i = 0; i < 5; ++i) at(right[i], {g.x2, 206 + 32.f * i, g.col, 30}); for (int i = 0; i < 5; ++i) at(Widgets + i, {kLeft, 418 + 30.f * i, 260, 28}); for (int i = 0; i < 3; ++i) at(Buttons + i, {g.x2, 418 + 30.f * i, g.col, 28});

        at(SearchKey, {kLeft + 100, 112, 170, 20}); at(SearchKeySet, {kLeft + 290, 106, 70, 32}); at(Hidden, {kLeft, 150, 280, 30}); at(Folders, {kLeft, 232, g.col, g.lists}); at(Excludes, {g.x2, 232, g.col, g.lists});
        float y = 242 + g.lists; at(AddFolder, {kLeft, y, 90, 32}); at(RemoveFolder, {kLeft + 98, y, 90, 32}); at(ExcludeText, {g.x2 + 8, y + 7, g.col - 188, 20}); at(AddExclude, {g.x2 + g.col - 164, y, 70, 32}); at(RemoveExclude, {g.x2 + g.col - 86, y, 86, 32});
        at(Look, {kLeft + 210, 104, 190, 32}); at(WithWindows, {kLeft, 150, 400, 30}); at(RestoreKey, {kLeft + 218, 202, 170, 20}); at(RestoreKeySet, {kLeft + 408, 196, 70, 32});

        at(Changes, {kLeft, 120, g.w, g.changes}); at(UndoOne, {kLeft, 128 + g.changes, 130, 32}); at(UndoAll, {kLeft + 138, 128 + g.changes, 100, 32}); at(Backups, {kLeft, g.backups, 300, g.saved});
        x = kLeft + 318; at(UseBackup, {x, g.backups, 150, 32}); at(Defaults, {x, g.backups + 40, 150, 32}); at(SafeOn, {x + 160, g.backups, 150, 32}); at(Report, {x + 160, g.backups + 40, 150, 32}); at(Logs, {x + 160, g.backups + 80, 150, 32});
        at(Install, {kLeft, c.h - 180, 220, 38}); at(UpdateFile, {kLeft, c.h - 180, 260, 38}); at(GoBack, {kLeft, c.h - 132, 180, 34}); at(Remove, {kLeft + 190, c.h - 132, 160, 34}); if (page_ == Updates) { bool offer = canInstall_ && !installed_; show(c_[Install], offer); show(c_[UpdateFile], !offer); } fitLists();
    }

    // ------------------------------------------------------------ look
    struct Pen {   // the few kinds of text this window uses
        ui::Canvas& c; const ui::Palette& p; ui::Font f, tiny, head;
        Pen(ui::Canvas& x, const ui::Palette& q) : c(x), p(q) { f.size = 13; tiny.size = 11.5f; tiny.wrap = true; head.size = 13; head.weight = 600; }
        void line(const std::wstring& t, float x, float y, float w = 400) { c.text(t, {x, y, w, 22}, f, p.text); } void title(const std::wstring& t, float x, float y, float w) { c.text(t, {x, y, w, 22}, head, p.text); }
        void hint(const std::wstring& t, const Rect& r, bool bad = false) { c.text(t, r, tiny, bad ? p.warn : p.dim); } void box(const Rect& r) { c.fill(r, p.control, 6); c.frame(r, p.border, 1, 6); }
    };
    void paint(ui::Canvas& c) override {
        auto& p = colors(); Pen k(c, p); auto g = grid(); ui::Font big; big.size = 20; big.weight = 600; c.fill({0, 0, kSide, c.height()}, p.panel); c.line(kSide, 0, kSide, c.height(), p.border);
        c.text(L"WinCore", {24, 14, kSide - 30, 32}, big, p.text); k.hint(std::format(L"Version {}", kVersion), {24, c.height() - 34, kSide - 30, 20}); if (!built_) return;
        static const wchar_t* titles[] = {L"Home", L"Bar", L"Search", L"General", L"Recovery", L"Updates"}; c.text(titles[page_], {kLeft, 16, g.w, 32}, big, p.text); if (!status_.empty()) k.hint(status_, {kLeft, c.height() - 46, g.w, 38}, badStatus_);
        switch (page_) { case Home: home(k, g); break; case Bar: barPage(k, g); break; case Search: search(k, g); break; case General: general(k, g); break; case Recovery: recovery(k, g); break; case Updates: updates(k, g); break; }
    }
    std::wstring stateText(const wchar_t* part, const wchar_t* path) const {
        if (safe_) return L"Off in Safe Mode"; if (!config_.on(path)) return L"Off";
        switch (parts_.state(part)) { case Part::Running: case Part::Elsewhere: return L"Running"; case Part::GaveUp: return L"Stopped after three crashes in five minutes"; case Part::Closed: return L"Closed"; default: return L"Starting"; }
    }
    void home(Pen& k, const Grid& g) {
        auto& c = k.c; auto& p = k.p; if (safe_) { c.fill({kLeft, 56, g.w, 46}, p.selection, 8); auto f = k.f; f.wrap = true; c.text(autoSafe_ ? L"Safe Mode, because WinCore did not start properly three times in a row. Nothing else is running." : L"Safe Mode: the bar and the background search stay off.", {kLeft + 14, 56, g.w - 190, 46}, f, p.contrast ? p.onAccent : p.text); }
        struct Card { wchar_t g; const wchar_t* name; std::wstring text; } cards[] = {{0xE90E, L"Bar", stateText(L"bar", L"bar.enabled") + (gaveUp(L"bar") ? L"" : L"  ·  an extra taskbar with themes; Windows' own stays")}, {0xE721, L"Search", stateText(L"search", L"search.enabled") + (gaveUp(L"search") ? L"" : L"  ·  " + config_.str(L"search.hotkey") + L" finds files, apps and settings")}, {0xE8B7, L"Files", L"Tabs, previews, ZIP and 7z, fast copying"}, {0xE9D9, L"Monitor", game::active() ? L"Game Mode is on" : L"Processor, memory, programs, startup apps, Game Mode"}, {0xEDA2, L"Disk Space", L"See what fills your drives and find duplicates"}};
        for (int i = 0; i < 5; ++i) { Rect r{kLeft, cardTop(i), g.w, 62}; c.fill(r, p.panel, 8); c.frame(r, p.border, 1, 8); c.glyph(cards[i].g, {r.x + 14, r.y + 13, 36, 36}, 22, p.accent); k.title(cards[i].name, r.x + 62, r.y + 10, 240); auto f = k.tiny; f.wrap = false; c.text(cards[i].text, {r.x + 62, r.y + 32, r.w - 250, 20}, f, p.dim); }
        k.hint(L"Closes the bar, ends Game Mode and puts Windows' settings back. Also in the Start menu, and with " + config_.str(L"general.restoreHotkey") + L".", {kLeft + 244, c.height() - 94, g.w - 244, 40});
    }
    void barPage(Pen& k, const Grid& g) {
        preview(k.c, {kLeft, 62, g.w, 84}); k.line(L"Position", kLeft, 211); const wchar_t* names[] = {L"Thickness", L"Icon size", L"Opacity"}; std::wstring v[] = {std::to_wstring(config_.num(L"bar.size")), std::to_wstring(config_.num(L"bar.iconSize")), std::to_wstring(theme_.opacity) + L"%"}; auto mid = k.f; mid.align = ui::Align::Center;
        for (int i = 0; i < 3; ++i) { k.line(names[i], kLeft, 252 + 36.f * i); k.c.text(v[i], {kLeft + 182, 252 + 36.f * i, 46, 22}, mid, k.p.text); } k.title(L"Information on the bar", kLeft, 388, 300); k.title(L"Buttons on the bar", g.x2, 388, 300); k.hint(L"Right-click a program on the bar to pin it.", {g.x2, 514, g.col, 36});
    }
    void preview(ui::Canvas& c, const Rect& r) const {
        auto& t = theme_; float a = (float)t.opacity / 100; c.gradient(r, ui::rgb(0x2F6FB5), ui::rgb(0x6A4FA0), 8, true); Rect b{r.x + 14, r.y + (r.h - 46) / 2, r.w - 28, 46}; c.gradient(b, ui::rgb(t.top, a), ui::rgb(t.bottom, a)); if (t.shape == L"glass") c.gradient({b.x, b.y, b.w, b.h * .45f}, ui::rgb(0xFFFFFF, .28f), ui::rgb(0xFFFFFF, .06f)); c.frame(b, ui::rgb(t.line));
        float rad = t.shape == L"round" ? 6.f : t.shape == L"glass" ? 4.f : 0; ui::Font f; f.size = (float)t.fontSize; f.family = t.font; c.glyph(0xE80A, {b.x + 8, b.y, 34, b.h}, 18, ui::rgb(t.accent)); c.glyph(0xE721, {b.x + 46, b.y, 34, b.h}, 16, ui::rgb(t.text)); Rect one{b.x + 92, b.y + 5, 130, b.h - 10}, two{b.x + 226, b.y + 5, 130, b.h - 10};
        c.fill(one, ui::rgb(t.active), rad); c.fill(two, ui::rgb(t.hover), rad); if (t.shape == L"bevel") { c.frame(one, ui::rgb(0x404040)); c.frame(two, ui::rgb(0xFFFFFF)); } c.text(L"Active window", one.inset(12, 0), f, ui::rgb(t.text)); c.text(L"Under the mouse", two.inset(12, 0), f, ui::rgb(t.text));
        f.align = ui::Align::Right; c.text(L"12:45", {b.right() - 90, b.y + 5, 78, 18}, f, ui::rgb(t.text)); f.size *= .9f; c.text(L"17 Dec", {b.right() - 90, b.y + 23, 78, 16}, f, ui::rgb(t.dim));
    }
    void search(Pen& k, const Grid& g) {
        k.hint(L"WinCore keeps its own list of file names. Windows Search is not changed or replaced.", {kLeft, 62, g.w, 22}); k.line(L"Shortcut", kLeft, 111); k.box({kLeft + 92, 106, 190, 32}); if (!keyProblem_.empty()) k.hint(keyProblem_, {kLeft + 372, 103, g.w - 372, 38}, true);
        k.title(L"Search in", kLeft, 204, g.col); k.title(L"Leave out", g.x2, 204, g.col); if (folders_.empty()) k.hint(L"Empty means all drives of this computer", {kLeft + 80, 204, g.col - 80, 22}); for (float x : {kLeft, g.x2}) k.c.frame({x - 1, 231, g.col + 2, g.lists + 2}, k.p.border); k.box({g.x2, 242 + g.lists, g.col - 172, 32});
    }
    void general(Pen& k, const Grid& g) {
        k.hint(L"WinCore works without administrator rights, sends nothing to anyone and never goes online by itself.", {kLeft, 62, g.w, 22}); k.line(L"Colors of WinCore's windows", kLeft, 109, 200); k.line(L"Restore the Windows desktop", kLeft, 201, 200); k.box({kLeft + 210, 196, 190, 32});
        k.hint(keyProblem_.empty() ? L"This shortcut works whenever WinCore is running." : keyProblem_, {kLeft, 236, g.w, 22}, !keyProblem_.empty());
    }
    void recovery(Pen& k, const Grid& g) {
        k.title(changes_.empty() ? L"WinCore has not changed anything in Windows" : L"What WinCore changed in Windows", kLeft, 60, g.w); k.hint(L"Every change is written down before it is made, so it can always be put back.", {kLeft, 84, g.w, 20}); k.c.frame({kLeft - 1, 119, g.w + 2, g.changes + 2}, k.p.border);
        k.title(L"Earlier settings", kLeft, g.backups - 28, 300); k.c.frame({kLeft - 1, g.backups - 1, 302, g.saved + 2}, k.p.border); k.title(L"When something is wrong", kLeft + 478, g.backups - 28, 200);
    }
    void updates(Pen& k, const Grid& g) {
        float y = 62; k.line(installed_ ? L"WinCore is installed for you. No other user of this computer is affected." : canInstall_ ? L"You are trying WinCore from a folder. Installing adds it to the Start menu, for you only." : L"This is a development build that runs from its folder.", kLeft, y, g.w); y += 30;
        k.hint(setup::updateKey().empty() ? L"This build has no update key, so it refuses update packages." : L"Updates must be signed with the key " + setup::fingerprint(setup::updateKey()) + L". WinCore never looks for updates by itself.", {kLeft, y, g.w, 22}); y += 42; k.title(L"Does this computer fit?", kLeft, y, 300); y += 30;
        for (auto& x : checks_) { k.c.glyph(x.ok ? 0xE73E : 0xE7BA, {kLeft, y, 20, 22}, 14, x.ok ? k.p.good : k.p.warn); k.line(x.what, kLeft + 28, y, 180); k.c.text(x.found, {kLeft + 210, y, g.w - 210, 22}, k.f, k.p.dim); y += 28; }
    }
    LRESULT handle(UINT m, WPARAM w, LPARAM l) override {
        if (m == showMessage()) { popup((int)std::min<WPARAM>(w, kPageCount - 1)); return 0; } if (m == explorer_) { tray(true); return 0; }
        switch (m) {
            case WM_APP + 60: if (LOWORD(l) == WM_CONTEXTMENU) trayMenu({(short)LOWORD(w), (short)HIWORD(w)}); else if (LOWORD(l) == NIN_SELECT || LOWORD(l) == NIN_KEYSELECT) popup(page_); return 0;
            case WM_HOTKEY: restore(); return 0;
            case WM_TIMER: if (w == 1) { KillTimer(h_, 1); hub::startWentWell(); SetTimer(h_, 2, 5000, nullptr); } if (w == 2 && parts_.anyElsewhere()) { parts_.check(); refresh(); } return 0;
            case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {px(900), px(660)}; return 0;
            case WM_CLOSE: if (!needed() || !trayOn_) { leave(); return 0; } ShowWindow(h_, SW_HIDE); if (!saidHidden_) { saidHidden_ = true; note(L"WinCore keeps running here", L"The bar or the search shortcut needs it. Right-click this icon to quit."); } return 0;
            case WM_ENDSESSION: if (w) hub::startWentWell(); return 0;
        }
        return Window::handle(m, w, l);
    }
};

// Both work without the main window, so they also help when that one does not start.
static int restoreNow() {
    return ui::runApp(L"restore", [] { auto r = hub::restoreDesktop(); std::wstring t; for (auto& s : r.done) t += s + L".\n"; for (auto& s : r.notes) t += L"\n" + s; ui::tell(nullptr, L"The Windows desktop is restored", t, !r.notes.empty()); PostQuitMessage(0); return true; });
}
static int uninstallNow() {
    return ui::runApp(L"uninstall", [] {
        auto a = ui::question(nullptr, L"Remove WinCore?", L"Everything WinCore changed in Windows is put back first. Then WinCore's own files are deleted, and nothing else.", L"Remove, keep my settings", L"Remove with settings", true); PostQuitMessage(0); if (a == ui::Answer::Cancel) return true;
        std::vector<std::wstring> args{L"uninstall", L"--yes", L"--window", L"--wait", std::to_wstring(GetCurrentProcessId())}; if (a == ui::Answer::Second) args.push_back(L"--settings"); if (auto r = setup::runFromCopy(args, false); !r) ui::tell(nullptr, L"WinCore was not removed", r.error().text(), true); return true; });
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    auto args = commandArgs(); auto has = [&](const wchar_t* a) { return std::ranges::find(args, a) != args.end(); }; if (has(L"--restore")) return restoreNow(); if (has(L"--uninstall")) return uninstallNow();
    int page = 0; for (size_t i = 0; i + 1 < args.size(); ++i) if (args[i] == L"--page") for (int k = 0; k < kPageCount; ++k) if (args[i + 1] == kPages[k]) page = k;
    Handle one = claimProgram(L"hub"); if (!one) { if (!has(L"--background")) { AllowSetForegroundWindow(ASFW_ANY); SendNotifyMessageW(HWND_BROADCAST, showMessage(), (WPARAM)page, 0); } return 0; }
    std::unique_ptr<HubWindow> w;
    return ui::runApp(L"hub", [&] { bool bad = hub::beginStart() >= hub::kBadStarts; w = std::make_unique<HubWindow>(page, bad || has(L"--safe-mode"), bad, has(L"--pin")); return w->open(has(L"--background") && !bad); }, [&] { w.reset(); });
}
