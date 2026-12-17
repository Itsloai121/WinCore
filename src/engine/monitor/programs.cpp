#include "programs.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <format>
namespace wc::programs {
std::vector<Program> running() {
    std::vector<Program> v;
    Handle s(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W e{sizeof e};
    if (!s) return v;
    for (BOOL ok = Process32FirstW(s.get(), &e); ok; ok = Process32NextW(s.get(), &e)) {
        Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID));
        if (!p) continue;
        wchar_t path[1024]; DWORD n = 1024; PROCESS_MEMORY_COUNTERS m{};
        GetProcessMemoryInfo(p.get(), &m, sizeof m);
        v.push_back({e.th32ProcessID, e.szExeFile, QueryFullProcessImageNameW(p.get(), 0, path, &n) ? path : L"", m.WorkingSetSize});
    }
    return v;
}
Status canEnd(DWORD pid) {
    if (pid <= 4) return failWith(L"This is part of Windows");
    if (pid == GetCurrentProcessId()) return failWith(L"This is the program you are using");
    Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!p) return fail(L"Windows does not allow access to this program");
    BOOL critical = FALSE;
    if (!IsProcessCritical(p.get(), &critical) || critical) return failWith(L"Windows would stop working without this program");
    PROCESS_PROTECTION_LEVEL_INFORMATION prot{};
    if (GetProcessInformation(p.get(), ProcessProtectionLevelInfo, &prot, sizeof prot) && prot.ProtectionLevel != PROTECTION_LEVEL_NONE) return failWith(L"Windows protects this program (often security software)");
    wchar_t path[1024]; DWORD n = 1024;
    if (QueryFullProcessImageNameW(p.get(), 0, path, &n)) {
        static const wchar_t* keep[] = {L"csrss.exe", L"wininit.exe", L"winlogon.exe", L"services.exe", L"lsass.exe", L"smss.exe", L"svchost.exe", L"dwm.exe", L"fontdrvhost.exe", L"sihost.exe"};
        for (auto* k : keep) if (iequals(nameOf(path), k) && isInside(path, knownFolder(FOLDERID_Windows))) return failWith(L"This is part of Windows");
    }
    return {};
}
Status end(DWORD pid) {
    if (auto r = canEnd(pid); !r) return r;
    Handle p(OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid));
    if (!p || !TerminateProcess(p.get(), 1)) return fail(L"The program could not be ended");
    WaitForSingleObject(p.get(), 3000);
    logInfo(L"Ended program {}", pid);
    return {};
}
std::wstring startedAt(DWORD pid) {
    Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)); FILETIME c, x, y, z;
    return p && GetProcessTimes(p.get(), &c, &x, &y, &z) ? std::format(L"{:08x}{:08x}", c.dwHighDateTime, c.dwLowDateTime) : L"";
}
Command endCommand(DWORD pid, const std::wstring& name) { wchar_t s[MAX_PATH]; GetSystemDirectoryW(s, MAX_PATH); return {join(s, L"taskkill.exe"), std::format(L"/F /PID {} /FI {}", pid, quoteArg(L"IMAGENAME eq " + name))}; }
Status endAsAdministrator(HWND owner, DWORD pid) {
    if (auto r = canEnd(pid); !r) return r;
    auto when = startedAt(pid); std::wstring name; for (auto& p : running()) if (p.pid == pid) name = p.name; if (when.empty() || name.empty()) return failWith(L"The program has already ended");
    auto c = endCommand(pid, name); SHELLEXECUTEINFOW s{sizeof s}; s.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC; s.hwnd = owner; s.lpVerb = L"runas"; s.lpFile = c.tool.c_str(); s.lpParameters = c.args.c_str(); s.nShow = SW_HIDE;
    if (!ShellExecuteExW(&s)) return fail(L"Administrator rights were not given");
    Handle h(s.hProcess); if (h) WaitForSingleObject(h.get(), 10000);
    for (int i = 0; i < 20 && startedAt(pid) == when; ++i) Sleep(100);
    if (startedAt(pid) == when) return failWith(L"Windows did not let WinCore end this program, not even as administrator");
    logInfo(L"Ended program {} as administrator", pid); return {};
}
}
