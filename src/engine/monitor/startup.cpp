#include "startup.h"
#include "core/fs.h"
#include "core/journal.h"
#include "core/text.h"
#include <shlobj.h>
#include <algorithm>
namespace wc::monitor {
static const wchar_t kRun[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", kApproved[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved";
StartupPlaces StartupPlaces::real() { return {kRun, kApproved, knownFolder(FOLDERID_Startup), join(dataDir(), L"startup-off"), true}; }
// Task Manager keeps its own on/off marks here. The format is not documented, so it is only read, and only believed when it looks as expected.
static bool offInWindows(HKEY root, const std::wstring& key, const std::wstring& name) { auto v = journal::readRegistry(root, key, name); return v && v->type == REG_BINARY && v->data.size() == 12 && (v->data[0] & 1) && v->data[0] < 16; }
static void readRun(std::vector<StartupApp>& out, HKEY root, const std::wstring& key, REGSAM view, const std::wstring& source, const std::wstring& approved, bool mine) {
    Key k; if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | view, k.put())) return;
    for (DWORD i = 0;; ++i) {
        wchar_t name[1024]; DWORD n = 1024, type = 0, size = 0; LSTATUS r = RegEnumValueW(k.get(), i, name, &n, nullptr, &type, nullptr, &size);
        if (r == ERROR_NO_MORE_ITEMS) break; if (r || (type != REG_SZ && type != REG_EXPAND_SZ)) continue;
        std::wstring v(size / 2 + 1, 0); size = (DWORD)(v.size() * 2); if (RegQueryValueExW(k.get(), name, nullptr, nullptr, reinterpret_cast<BYTE*>(v.data()), &size)) continue;
        v.resize(wcslen(v.c_str())); if (v.empty()) continue;
        StartupApp a; a.name = *name ? name : L"(no name)"; a.command = v; a.source = source; a.key = key; a.value = name; a.canChange = mine;
        if (offInWindows(root, approved, name)) { a.on = false; a.canChange = false; a.why = L"Switched off in Windows"; } else if (!mine) a.why = L"For all users: change it in Windows Settings";
        out.push_back(std::move(a));
    }
}
static void readFolder(std::vector<StartupApp>& out, const std::wstring& folder, HKEY root, const std::wstring& approved, bool mine) {
    listFolder(folder, [&](const DirEntry& d) {
        if (d.folder() || iequals(d.name, L"desktop.ini")) return true;
        StartupApp a; auto n = std::wstring(d.name); a.name = extOf(n) == L"lnk" || extOf(n) == L"url" ? n.substr(0, n.size() - 4) : n; a.file = join(folder, n); a.command = a.file; a.source = L"Startup folder"; a.canChange = mine;
        if (offInWindows(root, approved, n)) { a.on = false; a.canChange = false; a.why = L"Switched off in Windows"; } else if (!mine) a.why = L"For all users: change it in Windows Settings";
        out.push_back(std::move(a)); return true;
    });
}
std::vector<StartupApp> startupApps(const StartupPlaces& p) {
    std::vector<StartupApp> v; readRun(v, HKEY_CURRENT_USER, p.runKey, 0, L"Your account", p.approvedKey + L"\\Run", true); readFolder(v, p.folder, HKEY_CURRENT_USER, p.approvedKey + L"\\StartupFolder", true);
    if (p.machine) {
        readRun(v, HKEY_LOCAL_MACHINE, kRun, KEY_WOW64_64KEY, L"All users", std::wstring(kApproved) + L"\\Run", false); readRun(v, HKEY_LOCAL_MACHINE, kRun, KEY_WOW64_32KEY, L"All users", std::wstring(kApproved) + L"\\Run32", false);
        readFolder(v, knownFolder(FOLDERID_CommonStartup), HKEY_LOCAL_MACHINE, std::wstring(kApproved) + L"\\StartupFolder", false);
    }
    for (auto& c : journal::pending(L"startup")) {   // the ones WinCore switched off are no longer where Windows looks
        StartupApp a; a.on = false; a.canChange = true; a.change = c.id; a.why = L"Switched off by WinCore";
        if (c.kind == L"registry" && iequals(c.target[L"key"].str(), p.runKey)) { a.name = a.value = c.target[L"name"].str(); a.key = p.runKey; if (journal::readRegistry(HKEY_CURRENT_USER, a.key, a.value)) continue; journal::RegValue r; if (auto d = unhex(utf8(c.before[L"data"].str()))) r.data = *d; a.command = r.asText(); a.source = L"Your account"; }
        else if (c.kind == L"file" && isInside(c.target[L"to"].str(), p.parked)) { a.file = c.target[L"from"].str(); if (exists(a.file)) continue; a.command = a.file; auto n = nameOf(a.file); a.name = extOf(n) == L"lnk" ? n.substr(0, n.size() - 4) : n; a.source = L"Startup folder"; }
        else continue;
        v.push_back(std::move(a));
    }
    std::ranges::sort(v, [](auto& a, auto& b) { return lower(a.name) < lower(b.name); });
    return v;
}
Status switchStartup(const StartupApp& a, bool on, const StartupPlaces& p) {
    if (!a.canChange) return failWith(a.why.empty() ? L"This cannot be changed here" : a.why);
    if (on) {
        if (!a.change) return {};
        auto u = journal::undoOne(a.change); if (u.restored != 1) return failWith(u.notes.empty() ? L"It could not be switched on again" : u.notes[0]);
        return {};
    }
    if (!a.file.empty()) { if (auto r = makeFolders(p.parked); !r) return r; return journal::moveFile(L"startup", a.file, join(p.parked, nameOf(a.file))); }
    return journal::deleteRegistry(L"startup", a.key, a.value);
}
}
