#include "setup.h"
#include "core/fs.h"
#include "core/journal.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/bar/screen.h"
#include "engine/hub/recovery.h"
#include <propkey.h>
#include <propvarutil.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <algorithm>
#include <format>
namespace wc::setup {
using Microsoft::WRL::ComPtr;
Places standardPlaces() { return {join(join(knownFolder(FOLDERID_LocalAppData), L"Programs"), L"WinCore"), join(knownFolder(FOLDERID_Programs), L"WinCore"), L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WinCore"}; }
bool installed(const Places& p) { return exists(join(p.app, kMain)) && load(p.app).has_value(); }
bool runsInstalled(const Places& p) { return isInside(exePath(), p.app); }

static std::vector<DWORD> programsIn(const std::wstring& folder) {
    std::vector<DWORD> v; Handle s(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)); PROCESSENTRY32W e{sizeof e}; if (!s) return v;
    for (BOOL ok = Process32FirstW(s.get(), &e); ok; ok = Process32NextW(s.get(), &e)) { if (e.th32ProcessID == GetCurrentProcessId() || !istarts(e.szExeFile, L"wincore")) continue; Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID)); wchar_t path[1024]; DWORD n = 1024; if (p && QueryFullProcessImageNameW(p.get(), 0, path, &n) && isInside(path, folder)) v.push_back(e.th32ProcessID); }
    return v;
}
Status closePrograms(const std::wstring& folder, DWORD waitMs) {
    auto until = GetTickCount64() + waitMs; for (;;) {
        auto v = programsIn(folder); if (v.empty()) return {}; for (auto pid : v) askToQuit(pid);
        if (GetTickCount64() > until) return failWith(L"A WinCore window is still busy. Close all WinCore windows and try again"); Sleep(300);
    }
}
// Writes each file from the very bytes that were checked, so nothing can be swapped in between.
static Status stage(const std::wstring& from, const Manifest& m, const std::wstring& to) {
    if (auto r = removeTree(to); !r) return r; if (auto r = makeFolders(to); !r) return r;
    for (auto& f : m.files) {
        auto b = readFile(join(from, f.name), 500ull << 20); if (!b) return failWith(std::format(L"{} is missing or cannot be read", f.name), b.error().code); if (b->size() != f.size || sha256(*b) != f.sha256) return failWith(std::format(L"{} is damaged or was changed", f.name));
        auto at = join(to, f.name); if (auto r = makeFolders(parentOf(at)); !r) return r; if (auto r = writeFileAtomic(at, *b); !r) return r;
    }
    return writeFileAtomic(join(to, kManifest), write(m));
}
static Status move(const std::wstring& a, const std::wstring& b) { for (int i = 0;; ++i) { if (MoveFileExW(longPath(a).c_str(), longPath(b).c_str(), 0)) return {}; DWORD e = GetLastError(); if (i == 20 || (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION)) return fail(L"A program folder could not be renamed", e); Sleep(150); } }   // a virus scanner may still be reading the new files
static Status swapIn(const Places& p) {
    bool had = exists(p.app); if (auto r = removeTree(p.old()); !r) return r; if (had) if (auto r = move(p.app, p.old()); !r) return r;
    if (auto r = move(p.staged(), p.app); !r) { if (had) (void)move(p.old(), p.app); return r; } return {};
}
static void swapBack(const Places& p) { (void)removeTree(p.staged()); if (move(p.app, p.staged()) && exists(p.old())) (void)move(p.old(), p.app); (void)removeTree(p.staged()); }

static Status shortcut(const std::wstring& file, const std::wstring& exe, const std::wstring& args, const std::wstring& tip) {
    ComPtr<IShellLinkW> l; ComPtr<IPersistFile> f; HRESULT h = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&l)); if (FAILED(h)) return failWith(L"Windows could not make a shortcut", (DWORD)h);
    l->SetPath(exe.c_str()); l->SetArguments(args.c_str()); l->SetDescription(tip.c_str()); l->SetWorkingDirectory(parentOf(exe).c_str()); h = l.As(&f); if (SUCCEEDED(h)) h = f->Save(file.c_str(), TRUE); return FAILED(h) ? failWith(L"A shortcut could not be saved", (DWORD)h) : Status{};
}
struct Link { const wchar_t *name, *program, *args, *tip; };
static constexpr Link kLinks[] = {{L"WinCore", L"wincore.exe", L"", L"Settings, bar, updates and recovery"}, {L"WinCore Files", L"wincore-files.exe", L"", L"File manager with tabs"}, {L"WinCore Search", L"wincore-search.exe", L"", L"Find files, apps and settings"}, {L"WinCore Monitor", L"wincore-monitor.exe", L"", L"Processor, memory, programs and Game Mode"}, {L"WinCore Disk Space", L"wincore-disk.exe", L"", L"See what fills your drives"}, {L"Restore Windows desktop", L"wincore.exe", L"--restore", L"Closes the WinCore bar and puts Windows' own settings back"}};
static Status registerApp(const Places& p, const Manifest& m) {
    if (auto r = makeFolders(p.startMenu); !r) return r; for (auto& l : kLinks) if (auto r = shortcut(join(p.startMenu, std::wstring(l.name) + L".lnk"), join(p.app, l.program), l.args, l.tip); !r) return r;
    Key k; LSTATUS e = RegCreateKeyExW(HKEY_CURRENT_USER, p.uninstallKey.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, k.put(), nullptr); if (e) return fail(L"WinCore could not be added to Windows' list of apps", (DWORD)e);
    auto text = [&](const wchar_t* n, const std::wstring& v) { RegSetValueExW(k.get(), n, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)(v.size() + 1) * 2); }; auto number = [&](const wchar_t* n, DWORD v) { RegSetValueExW(k.get(), n, 0, REG_DWORD, (const BYTE*)&v, 4); }; uint64_t size = 0; for (auto& f : m.files) size += f.size;
    text(L"DisplayName", L"WinCore"); text(L"DisplayVersion", m.version); text(L"DisplayIcon", join(p.app, kMain)); text(L"InstallLocation", p.app); text(L"Publisher", L"WinCore (open source)"); text(L"UninstallString", quoteArg(join(p.app, kMain)) + L" --uninstall"); text(L"QuietUninstallString", quoteArg(join(p.app, L"wincore-cli.exe")) + L" uninstall --yes"); number(L"EstimatedSize", (DWORD)(size / 1024)); number(L"NoModify", 1); number(L"NoRepair", 1); return {};
}
static Status putInPlace(const std::wstring& from, const Manifest& m, const Places& p, const Say& say) {
    if (m.minBuild > windowsInfo().build) return failWith(std::format(L"This version needs Windows build {} or newer", m.minBuild));
    say(L"Checking and copying files"); if (auto r = stage(from, m, p.staged()); !r) { (void)removeTree(p.staged()); return r; }
    say(L"Closing WinCore windows"); if (auto r = closePrograms(p.app, p.patience); !r) { (void)removeTree(p.staged()); return r; }
    if (auto r = swapIn(p); !r) { (void)removeTree(p.staged()); return r; } return {};
}
Status install(const std::wstring& from, const Places& p, const Say& say) {
    if (auto bad = unsupportedReason(windowsInfo())) return failWith(*bad); auto m = load(from); if (!m) return failWith(L"This folder is not a complete WinCore release: " + m.error().text());
    if (isInside(from, p.app) || isInside(p.app, from)) return failWith(L"Unpack the release somewhere else and install it from there"); if (exists(p.app) && !load(p.app) && listFolder(p.app, [](auto&) { return false; }) != ERROR_FILE_NOT_FOUND) { bool any = false; listFolder(p.app, [&](auto&) { any = true; return false; }); if (any) return failWith(std::format(L"{} already contains other files. They are left alone", p.app)); }
    if (auto now = load(p.app); now && compareVersions(m->version, now->version) < 0) return failWith(std::format(L"Version {} is already installed and newer. Remove it first to install {}", now->version, m->version));
    if (auto r = putInPlace(from, *m, p, say); !r) return r; say(L"Adding shortcuts"); if (auto r = registerApp(p, *m); !r) { swapBack(p); return r; } logInfo(L"Version {} is installed", m->version); return {};
}
static Status starts(const Places& p, const std::wstring& version) {   // the new program must load on this computer and know its version
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE}; Handle in, out; if (!CreatePipe(in.put(), out.put(), &sa, 0)) return fail(L"No pipe"); SetHandleInformation(in.get(), HANDLE_FLAG_INHERIT, 0); STARTUPINFOW si{sizeof si}; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = out.get(); PROCESS_INFORMATION pi{}; auto exe = join(p.app, L"wincore-cli.exe"), line = quoteArg(exe) + L" version";
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, p.app.c_str(), &si, &pi)) return fail(L"The new version does not start"); Handle pr(pi.hProcess), th(pi.hThread); out.reset(); if (WaitForSingleObject(pr.get(), 20000) != WAIT_OBJECT_0) { TerminateProcess(pr.get(), 1); return failWith(L"The new version does not answer"); }
    char b[200]; DWORD n = 0; ReadFile(in.get(), b, 200, &n, nullptr); return wide(std::string_view(b, n)).find(version) != std::wstring::npos ? Status{} : failWith(L"The new version does not work on this computer");
}
Status update(const std::wstring& file, const Places& p, const Say& say, const UpdateChoice& o) {
    auto now = load(p.app); if (!now) return failWith(L"WinCore is not installed, so there is nothing to update"); auto dir = p.app + L".unpacked"; if (auto r = removeTree(dir); !r) return r; ScopeExit tidy([&] { (void)removeTree(dir); });
    say(L"Checking the signature"); auto m = unpackUpdate(file, o.key, dir); if (!m) return std::unexpected(m.error());
    if (compareVersions(m->version, now->version) <= 0) return failWith(std::format(L"This package has version {}, and {} is already installed. Older versions are refused, because they may have known faults", m->version, now->version));
    if (auto r = putInPlace(dir, *m, p, say); !r) return r;
    if (o.checkStart) { say(L"Trying the new version"); if (auto r = starts(p, m->version); !r) { logError(L"Version {} is taken back: {}", m->version, r.error().text()); swapBack(p); return failWith(L"The new version did not start, so the old one is back. " + r.error().text()); } }
    if (auto r = registerApp(p, *m); !r) logWarn(L"Shortcuts: {}", r.error().text()); logInfo(L"Updated from {} to {}", now->version, m->version); return {};
}
Status goBack(const Places& p, const Say& say) {
    auto old = load(p.old()); if (!old) return failWith(L"There is no earlier version to go back to"); if (auto r = verify(p.old(), *old, false); !r) return r; say(L"Closing WinCore windows"); if (auto r = closePrograms(p.app, p.patience); !r) return r;
    (void)removeTree(p.staged()); if (auto r = move(p.app, p.staged()); !r) return r; if (auto r = move(p.old(), p.app); !r) { (void)move(p.staged(), p.app); return r; } (void)move(p.staged(), p.old()); logInfo(L"Went back to {}", old->version); return registerApp(p, *old);
}
static void removeListed(const std::wstring& folder, Removed& r) {   // only files that WinCore installed; anything the user put there stays
    if (auto m = load(folder)) { for (auto& f : m->files) { auto at = longPath(join(folder, f.name)); if (DeleteFileW(at.c_str())) ++r.files; else if (GetLastError() != ERROR_FILE_NOT_FOUND) r.notes.push_back(std::format(L"{} could not be deleted", f.name)); } DeleteFileW(longPath(join(folder, kManifest)).c_str()); for (auto& f : m->files) for (auto d = parentOf(join(folder, f.name)); isInside(d, folder) && !iequals(d, folder); d = parentOf(d)) RemoveDirectoryW(longPath(d).c_str()); }
    if (!RemoveDirectoryW(longPath(folder).c_str()) && exists(folder)) listFolder(folder, [&](const DirEntry& d) { r.left.push_back(join(folder, d.name)); return r.left.size() < 20; });
}
// Only what WinCore writes there. WINCORE_DATA_DIR can point to a folder that holds other things too.
static void removeSettings(Removed& r) {
    auto d = dataDir(); for (auto* f : {L"backups", L"crashes", L"logs", L"opened", L"themes"}) if (auto t = removeTree(join(d, f)); !t) r.notes.push_back(std::format(L"{} could not be deleted: {}", f, t.error().text()));
    std::vector<std::wstring> own; listFolder(d, [&](const DirEntry& e) { if (!e.folder()) for (auto* f : {L"settings.json", L"changes.json", L"game.json", L"starts.json", L"search.idx", L"probe.tmp"}) if (istarts(e.name, f)) own.emplace_back(e.name); return true; });   // also "settings.json.123.tmp" after a crash
    for (auto& f : own) if (!DeleteFileW(longPath(join(d, f)).c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) r.notes.push_back(std::format(L"{} could not be deleted", f));
    RemoveDirectoryW(longPath(join(d, L"startup-off")).c_str());   // startup files that are still parked there belong to the user
    if (!RemoveDirectoryW(longPath(d).c_str()) && exists(d)) r.notes.push_back(d + L" stays, because it holds files that are not WinCore's");
}
Result<Removed> uninstall(const Places& p, bool settingsToo, const Say& say) {
    Removed r; if (!load(p.app) && !exists(p.startMenu)) return failWith(L"WinCore is not installed"); say(L"Putting the Windows desktop back"); auto d = hub::restoreDesktop(); r.notes = d.notes;
    say(L"Closing WinCore windows"); if (auto c = closePrograms(p.app, p.patience); !c) return std::unexpected(c.error());
    say(L"Undoing changes to Windows"); auto u = journal::undo(); r.notes.insert(r.notes.end(), u.notes.begin(), u.notes.end()); if (u.failed) return failWith(std::format(L"{} change{} to Windows could not be undone, so WinCore stays installed. Restart the computer and try again", u.failed, u.failed == 1 ? L"" : L"s"));
    say(L"Removing files"); for (auto& l : kLinks) DeleteFileW(join(p.startMenu, std::wstring(l.name) + L".lnk").c_str()); RemoveDirectoryW(p.startMenu.c_str()); for (auto& f : {p.app, p.old()}) if (exists(f)) removeListed(f, r); (void)removeTree(p.staged());
    RegDeleteTreeW(HKEY_CURRENT_USER, p.uninstallKey.c_str()); if (settingsToo) { say(L"Removing settings"); removeSettings(r); } return r;
}
static constexpr wchar_t kRun[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static std::wstring startLine() { return quoteArg(join(exeFolder(), kMain)) + L" --background"; }
bool startsWithWindows() { auto v = journal::readRegistry(HKEY_CURRENT_USER, kRun, L"WinCore"); return v && iequals(v->asText(), startLine()); }
Status setStartWithWindows(bool on) {
    if (on == startsWithWindows()) return {}; if (on) return journal::setRegistry(L"autostart", kRun, L"WinCore", journal::RegValue::text(startLine()));
    auto u = journal::undo(L"autostart"); if (startsWithWindows()) return journal::deleteRegistry(L"autostart", kRun, L"WinCore"); return u.failed ? failWith(L"The entry could not be removed") : Status{};
}
Status runFromCopy(const std::vector<std::wstring>& args, bool window) {
    auto b = readFile(join(exeFolder(), L"wincore-cli.exe"), 100 << 20); if (!b) return std::unexpected(b.error()); wchar_t t[MAX_PATH + 1]; GetTempPathW(MAX_PATH + 1, t); GUID g; (void)CoCreateGuid(&g); auto exe = join(t, std::format(L"wincore-setup-{:08x}{:04x}.exe", g.Data1, g.Data2)); if (auto r = writeFileAtomic(exe, *b); !r) return r;
    auto r = runProgram(exe, args, window ? CREATE_NEW_CONSOLE : CREATE_NO_WINDOW, parentOf(exe)); if (!r) { DeleteFileW(exe.c_str()); return std::unexpected(r.error()); } return {};
}
void deleteCopyWhenDone() {
    if (!istarts(nameOf(exePath()), L"wincore-setup-")) return; wchar_t sys[MAX_PATH]; if (!GetSystemDirectoryW(sys, MAX_PATH)) return; SetEnvironmentVariableW(L"WINCORE_COPY", exePath().c_str());   // not on the command line, where some characters of a path have a meaning
    auto cmd = join(sys, L"cmd.exe"), line = quoteArg(cmd) + L" /d /c for /l %i in (1,1,20) do @if exist \"%WINCORE_COPY%\" (del /f /q \"%WINCORE_COPY%\" & timeout /t 1 /nobreak >nul)"; STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
    if (CreateProcessW(cmd.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, sys, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
}
}
