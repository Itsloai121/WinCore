#include "recovery.h"
#include "core/config.h"
#include "core/fs.h"
#include "core/journal.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/bar/screen.h"
#include "engine/monitor/game.h"
#include <shellscalingapi.h>
#include <algorithm>
#include <format>
#include <functional>
namespace wc::hub {
static void endBar(Restored& r) {
    bool on = Config::load().on(L"bar.enabled"); if (on) if (auto s = Config::set(L"bar.enabled", false); !s) r.notes.push_back(L"The setting of the bar could not be saved: " + s.error().text());   // the bar sees this and closes
    if (!programRunning(L"bar")) { if (on) r.done.push_back(L"The bar is switched off"); return; }
    for (int i = 0; i < 60 && programRunning(L"bar"); ++i) Sleep(50);
    if (programRunning(L"bar")) {   // it hangs; only a program with exactly this name that belongs to this copy of WinCore may be ended
        auto want = join(exeFolder(), L"wincore-bar.exe"); EnumWindows([](HWND h, LPARAM l) -> BOOL {
            wchar_t t[64]{}, path[1024]; DWORD n = 1024, pid = 0; GetWindowTextW(h, t, 64); if (wcscmp(t, L"WinCore bar keeper")) return TRUE; GetWindowThreadProcessId(h, &pid); Handle p(OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
            if (p && QueryFullProcessImageNameW(p.get(), 0, path, &n) && iequals(path, *reinterpret_cast<std::wstring*>(l)) && TerminateProcess(p.get(), 1)) WaitForSingleObject(p.get(), 3000); return TRUE; }, (LPARAM)&want);
    }
    if (programRunning(L"bar")) r.notes.push_back(L"The bar did not close. Sign out of Windows and in again"); else r.done.push_back(L"The bar is closed");
}
Restored restoreDesktop() {
    Restored r; logInfo(L"Restoring the Windows desktop"); endBar(r);
    if (game::active()) { auto g = game::stop(); r.done.push_back(L"Game Mode is off"); r.notes.insert(r.notes.end(), g.notes.begin(), g.notes.end()); }
    for (auto* owner : {L"bar", L"game"}) if (!journal::pending(owner).empty()) { auto u = journal::undo(owner); if (u.restored) r.done.push_back(std::format(L"{} Windows setting{} put back", u.restored, u.restored == 1 ? L"" : L"s")); r.notes.insert(r.notes.end(), u.notes.begin(), u.notes.end()); }
    bar::repair();
    if (!GetShellWindow() && !FindWindowW(L"Shell_TrayWnd", nullptr)) {   // Windows' own desktop is missing, so bring that back too
        wchar_t w[MAX_PATH]; UINT n = GetWindowsDirectoryW(w, MAX_PATH); HDESK d = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS); bool here = d && GetThreadDesktop(GetCurrentThreadId()); wchar_t mine[64]{}, input[64]{}; DWORD g;
        if (here) { GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, mine, sizeof mine, &g); GetUserObjectInformationW(d, UOI_NAME, input, sizeof input, &g); } if (d) CloseDesktop(d);
        if (n && here && !wcscmp(mine, input)) { if (runProgram(join(w, L"explorer.exe"), {})) r.done.push_back(L"Windows Explorer is started again"); else r.notes.push_back(L"Windows Explorer is not running and did not start"); }
    }
    if (r.done.empty()) r.done.push_back(L"Nothing to do: the Windows desktop is as Windows made it");
    for (auto& n : r.notes) logWarn(L"Restore: {}", n); return r;
}
std::vector<CompatCheck> compatibility() {
    std::vector<CompatCheck> v; auto w = windowsInfo(); auto bad = unsupportedReason(w); v.push_back({L"Windows version", bad ? *bad : w.name(), !bad});
    SYSTEM_INFO s; GetNativeSystemInfo(&s); v.push_back({L"Processor", s.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? L"64-bit (x64)" : s.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? L"ARM64, runs through Windows' x64 emulation" : L"not supported", s.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 || s.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64});
    bool explorer = FindWindowW(L"Shell_TrayWnd", nullptr) != nullptr; v.push_back({L"Windows taskbar", explorer ? L"running" : L"not found; the bar works, but cannot reserve screen space", explorer});
    auto probe = join(dataDir(), L"probe.tmp"); bool writes = (bool)writeFileAtomic(probe, "x"); DeleteFileW(probe.c_str()); v.push_back({L"Settings folder", writes ? L"can be written" : L"cannot be written", writes});
    v.push_back({L"Administrator rights", elevated() ? L"WinCore runs as administrator, which it does not need" : L"not used", !elevated()}); return v;
}
static void replaceAll(std::wstring& s, const std::wstring& what, const std::wstring& with, bool wholeWord) {
    if (what.empty()) return; auto low = lower(s), w = lower(what); std::wstring out; size_t from = 0;
    for (size_t at = 0; (at = low.find(w, at)) != std::wstring::npos;) { size_t end = at + w.size(); bool word = !wholeWord || ((at == 0 || !iswalnum(low[at - 1])) && (end >= low.size() || !iswalnum(low[end]))); if (word) { out.append(s, from, at - from); out += with; from = end; } at = end; }
    s = out + s.substr(from);
}
std::wstring withoutNames(std::wstring t) {
    wchar_t b[300]; DWORD n = 300; if (GetEnvironmentVariableW(L"USERPROFILE", b, 300)) { std::wstring p = b; replaceAll(t, p, L"%USERPROFILE%", false); std::wstring twice; for (auto c : p) { twice += c; if (c == L'\\') twice += c; } replaceAll(t, twice, L"%USERPROFILE%", false); replaceAll(t, nameOf(p), L"<user>", true); }
    if (n = 300; GetUserNameW(b, &n)) replaceAll(t, b, L"<user>", true); if (n = 300; GetComputerNameW(b, &n)) replaceAll(t, b, L"<computer>", true); return t;
}
std::wstring report() {
    std::wstring o = std::format(L"WinCore {} diagnostic report\r\nThis file stays on your computer unless you share it. Names of the user and the computer are left out, but file and program names can appear, so read it first.\r\n\r\n", kVersion); auto line = [&](const std::wstring& s) { o += s + L"\r\n"; }; FILETIME now; GetSystemTimeAsFileTime(&now);
    line(L"Date: " + formatTime(now)); line(std::format(L"Installed in: {}", exeFolder())); for (auto& c : compatibility()) line(std::format(L"{} {}: {}", c.ok ? L"[ok]" : L"[!!]", c.what, c.found));
    MEMORYSTATUSEX m{sizeof m}; GlobalMemoryStatusEx(&m); line(std::format(L"Memory: {}, processors: {}", formatBytes(m.ullTotalPhys), GetActiveProcessorCount(ALL_PROCESSOR_GROUPS))); for (auto& s : bar::monitors()) line(std::format(L"Monitor: {}x{} at {},{}{}", s.area.right - s.area.left, s.area.bottom - s.area.top, s.area.left, s.area.top, s.primary ? L", main" : L""));
    for (auto* p : {L"hub", L"bar", L"search"}) line(std::format(L"{}: {}", p, programRunning(p) ? L"running" : L"not running"));
    line(L"\r\n--- Settings ---"); Json s = Config::load().root(); for (auto* priv : {L"files.tabs", L"search.folders", L"search.exclude", L"bar.pinned", L"game.priority"}) if (auto& v = s.path(priv); v.isArray()) s.setPath(priv, std::format(L"({} left out)", v.items().size())); line(wide(s.dump()));
    line(L"\r\n--- Changes to Windows that can be undone ---"); auto all = journal::pending(); for (auto& c : all) line(std::format(L"{}: {}", c.owner, c.description)); if (all.empty()) line(L"none");
    line(L"\r\n--- Crashes ---"); bool any = false; listFolder(crashFolder(), [&](const DirEntry& d) { any = true; line(std::wstring(d.name)); return true; }); if (!any) line(L"none");
    listFolder(logFolder(), [&](const DirEntry& d) { if (d.folder() || extOf(d.name) != L"log") return true; line(std::format(L"\r\n--- {} (last lines) ---", d.name)); auto t = readFile(join(logFolder(), d.name), 8 << 20); if (!t) return true; size_t at = t->size(); for (int i = 0; i < 41 && at != std::string::npos && at; ++i) at = t->rfind('\n', at - 1); line(wide(t->substr(at == std::string::npos ? 0 : at + 1))); return true; });
    return withoutNames(o);
}
}
