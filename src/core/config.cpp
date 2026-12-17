#include "config.h"
#include "fs.h"
#include "log.h"
#include "text.h"
#include <algorithm>
#include <format>
namespace wc {
static constexpr size_t kKeep = 10;

const Json& Config::defaults() {
    static const Json d = [] {
        Json j = Json::object();
        auto s = [&](const wchar_t* p, Json v) { j.setPath(p, std::move(v)); };
        auto list = [](std::initializer_list<const wchar_t*> l) { Json a = Json::array(); for (auto* i : l) a.push(i); return a; };
        s(L"version", 1);
        s(L"general.appearance", L"system");            // system, light, dark
        s(L"general.startWithWindows", false);
        s(L"general.restoreHotkey", L"Ctrl+Alt+Shift+R");
        s(L"search.enabled", false);
        s(L"search.hotkey", L"Ctrl+Alt+F");
        s(L"search.folders", list({}));                  // empty: all fixed drives
        s(L"search.exclude", list({L"%SystemRoot%", L"$Recycle.Bin", L"System Volume Information", L"%TEMP%", L"node_modules", L".git", L"INetCache"}));
        s(L"search.includeHidden", false);
        s(L"search.maxResults", 100);
        s(L"files.showHidden", false);
        s(L"files.showPreview", true);
        s(L"files.restoreTabs", true);
        s(L"files.tabs", list({}));
        s(L"files.copyThreads", 0);                      // 0: chosen from the number of processors
        s(L"bar.enabled", false);
        s(L"bar.edge", L"top");                          // top, bottom, left, right
        s(L"bar.allMonitors", false);
        s(L"bar.size", 44);
        s(L"bar.iconSize", 24);
        s(L"bar.labels", false);
        s(L"bar.centered", false);
        s(L"bar.hideWindowsTaskbar", false);             // uses Windows' own auto-hide setting, undone on exit
        s(L"bar.theme", L"Midnight");
        s(L"bar.widgets", list({L"cpu", L"memory", L"volume", L"battery", L"clock"}));
        s(L"bar.buttons", list({L"start", L"search", L"files"}));
        s(L"bar.pinned", list({}));
        s(L"bar.clockSeconds", false);
        s(L"monitor.intervalMs", 1000);
        s(L"game.active", false);
        s(L"game.powerPlan", true);
        s(L"game.keepAwake", true);
        s(L"game.pauseIndexing", true);
        s(L"game.calmPrograms", list({}));               // program names to give a lower priority
        s(L"updates.allowOlder", false);
        return j;
    }();
    return d;
}

// Limits for numbers, and allowed words for choices. Everything else only has to have the right type.
static bool allowed(const std::wstring& p, const Json& v) {
    static const struct { const wchar_t* p; double lo, hi; } nums[] = {
        {L"search.maxResults", 10, 500}, {L"files.copyThreads", 0, 32}, {L"bar.size", 28, 96}, {L"bar.iconSize", 16, 64}, {L"monitor.intervalMs", 500, 10000}, {L"version", 1, 1}};
    static const struct { const wchar_t* p; std::initializer_list<const wchar_t*> words; } words[] = {
        {L"general.appearance", {L"system", L"light", L"dark"}}, {L"bar.edge", {L"top", L"bottom", L"left", L"right"}}};
    for (auto& n : nums) if (p == n.p) return v.number(-1) >= n.lo && v.number(-1) <= n.hi;
    for (auto& w : words) if (p == w.p) return std::ranges::any_of(w.words, [&](auto* s) { return v.str() == s; });
    if (v.isArray()) return std::ranges::all_of(v.items(), [](auto& i) { return i.isString(); });
    return true;
}
static int repairAt(Json& j, const Json& def, const std::wstring& prefix) {
    int fixed = 0;
    for (auto& [k, d] : def.members()) {
        auto p = prefix.empty() ? k : prefix + L"." + k;
        Json& v = j.at(k);
        if (v.isNull()) v = d;                              // new setting, not an error
        else if (!v.sameType(d)) { v = d; ++fixed; }
        else if (d.isObject()) fixed += repairAt(v, d, p);
        else if (!allowed(p, v)) { v = d; ++fixed; }
    }
    return fixed;
}
int Config::repair(Json& j) {
    if (!j.isObject()) { j = defaults(); return 1; }
    return repairAt(j, defaults(), L"");
}

std::wstring Config::file() { return join(dataDir(), L"settings.json"); }
static std::wstring backupFolder() { return join(dataDir(), L"backups"); }
std::wstring sessionName(std::wstring_view what) { return std::format(L"Local\\WinCore.{}.{:016x}", what, std::hash<std::wstring>{}(lower(dataDir()))); }
UINT settingsChangedMessage() { static const UINT m = RegisterWindowMessageW(L"WinCore.SettingsChanged"); return m; }

std::vector<std::wstring> Config::backups() {
    std::vector<std::wstring> v;
    listFolder(backupFolder(), [&](const DirEntry& e) { if (!e.folder() && e.name.starts_with(L"settings-") && extOf(e.name) == L"json") v.push_back(join(backupFolder(), e.name)); return true; });
    std::ranges::sort(v, std::greater{});
    return v;
}
static Result<Json> readGood(const std::wstring& f) {
    auto t = readFile(f, 4 << 20);
    if (!t) return std::unexpected(t.error());
    auto j = Json::parse(*t);
    if (j && !j->isObject()) return failWith(L"not a settings file");
    return j;
}
Config Config::load() {
    Config c;
    auto j = readGood(file());
    if (!j && j.error().code != ERROR_FILE_NOT_FOUND && j.error().code != ERROR_PATH_NOT_FOUND) {
        logWarn(L"Settings could not be read: {}", j.error().text());
        c.note_ = L"Settings were damaged and have been reset.";
        for (auto& b : backups()) {
            auto k = readGood(b);
            if (k) { j = std::move(k); c.note_ = L"Settings were damaged. The backup " + nameOf(b) + L" is in use."; break; }
        }
    }
    c.root_ = j ? std::move(*j) : defaults();
    if (int n = repair(c.root_)) { logWarn(L"{} settings had invalid values and were reset", n); if (c.note_.empty()) c.note_ = std::format(L"{} invalid settings were reset.", n); }
    return c;
}
std::vector<std::wstring> Config::list(std::wstring_view p) const { std::vector<std::wstring> v; for (auto& i : root_.path(p).items()) v.push_back(i.str()); return v; }

static void keepBackup(const std::wstring& f) {
    // Only a readable file is worth keeping; a damaged one must not push out good backups.
    auto old = readGood(f);
    if (!old) return;
    SYSTEMTIME t; GetSystemTime(&t);
    auto name = std::format(L"settings-{:04}{:02}{:02}-{:02}{:02}{:02}-{:03}.json", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    if (auto r = writeFileAtomic(join(backupFolder(), name), old->dump()); !r) { logWarn(L"No settings backup: {}", r.error().text()); return; }
    auto all = Config::backups();
    for (size_t i = kKeep; i < all.size(); ++i) DeleteFileW(all[i].c_str());
}
Status Config::update(const std::function<void(Json&)>& fn) {
    NamedLock lock(sessionName(L"Settings"), 5000);
    if (!lock.held()) return failWith(L"Another WinCore program is busy saving settings", ERROR_TIMEOUT);
    Json before = load().root_, after = before;
    fn(after);
    repair(after);
    if (after == before && exists(file())) return {};
    keepBackup(file());
    if (auto r = writeFileAtomic(file(), after.dump()); !r) { logError(L"Settings not saved: {}", r.error().text()); return r; }
    SendNotifyMessageW(HWND_BROADCAST, settingsChangedMessage(), 0, 0);
    return {};
}
Status Config::reset() { return update([](Json& j) { j = defaults(); }); }
Status Config::restoreBackup(const std::wstring& f) {
    auto j = readGood(f);
    if (!j) return std::unexpected(j.error());
    return update([&](Json& r) { r = *j; });
}
}
