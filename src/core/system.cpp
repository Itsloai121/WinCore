#include "system.h"
#include "config.h"
#include "fs.h"
#include "log.h"
#include "text.h"
#include <bcrypt.h>
#include <commctrl.h>
#include <dbghelp.h>
#include <shellapi.h>
#include <winternl.h>
#include <algorithm>
#include <atomic>
#include <format>
namespace wc {

WindowsInfo windowsInfo() {
    static const WindowsInfo w = [] {
        WindowsInfo i; RTL_OSVERSIONINFOEXW v{}; v.dwOSVersionInfoSize = sizeof v;
        // RtlGetVersion is documented and, unlike GetVersionEx, does not depend on the program's manifest.
        if (auto f = reinterpret_cast<LONG(WINAPI*)(RTL_OSVERSIONINFOEXW*)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")); f && f(&v) == 0) {
            i.major = v.dwMajorVersion; i.minor = v.dwMinorVersion; i.build = v.dwBuildNumber; i.server = v.wProductType != VER_NT_WORKSTATION;
        }
        DWORD n = sizeof i.revision;
        RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", RRF_RT_REG_DWORD, nullptr, &i.revision, &n);
        return i;
    }();
    return w;
}
std::wstring WindowsInfo::name() const { return std::format(L"Windows {}{} (build {}.{})", build >= 22000 ? L"11" : std::to_wstring(major), server ? L" Server" : L"", build, revision); }
std::optional<std::wstring> unsupportedReason(const WindowsInfo& w) {
    if (w.major < 10 || w.build < kMinBuild) return std::format(L"WinCore needs Windows 10 version 1809 (build {}) or newer. This is build {}.", kMinBuild, w.build);
    return {};
}
bool elevated() {
    Handle t; TOKEN_ELEVATION e{}; DWORD n;
    return OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, t.put()) && GetTokenInformation(t.get(), TokenElevation, &e, sizeof e, &n) && e.TokenIsElevated;
}

static std::wstring gProgram = L"wincore";
static std::atomic<void (*)()> gOnCrash{nullptr};
static std::atomic<bool> gCrashing{false};
void onCrash(void (*fn)()) { gOnCrash = fn; }
std::wstring crashFolder() { return join(dataDir(), L"crashes"); }

static void writeDump(EXCEPTION_POINTERS* e) {
    (void)makeFolders(crashFolder());
    SYSTEMTIME t; GetLocalTime(&t);
    auto path = join(crashFolder(), std::format(L"{}-{:04}{:02}{:02}-{:02}{:02}{:02}.dmp", gProgram, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond));
    Handle f(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    MINIDUMP_EXCEPTION_INFORMATION i{GetCurrentThreadId(), e, FALSE};
    if (f) MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f.get(), MiniDumpNormal, e ? &i : nullptr, nullptr, nullptr);
    std::vector<std::wstring> dumps;   // keep the newest five
    listFolder(crashFolder(), [&](const DirEntry& d) { if (extOf(d.name) == L"dmp") dumps.emplace_back(d.name); return true; });
    std::ranges::sort(dumps, [](auto& a, auto& b) { return a.substr(a.find(L'-')) > b.substr(b.find(L'-')); });
    for (size_t k = 5; k < dumps.size(); ++k) DeleteFileW(join(crashFolder(), dumps[k]).c_str());
}
static LONG WINAPI crashed(EXCEPTION_POINTERS* e) {
    if (gCrashing.exchange(true)) return EXCEPTION_EXECUTE_HANDLER;   // a crash inside the crash handler
    if (auto f = gOnCrash.load()) __try { f(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    auto* r = e ? e->ExceptionRecord : nullptr;
    logError(L"{} crashed: code 0x{:08X} at {}", gProgram, r ? r->ExceptionCode : 0xE0000001, r ? r->ExceptionAddress : nullptr);
    writeDump(e);
    return EXCEPTION_EXECUTE_HANDLER;
}
static void endBadly() { crashed(nullptr); TerminateProcess(GetCurrentProcess(), 0xE0000001); }

bool startProgram(const std::wstring& program, StartOptions o) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS);
    PROCESS_MITIGATION_IMAGE_LOAD_POLICY p{}; p.NoRemoteImages = 1; p.NoLowMandatoryLabelImages = 1; p.PreferSystem32Images = 1;
    SetProcessMitigationPolicy(ProcessImageLoadPolicy, &p, sizeof p);
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    gProgram = program;
    logOpen(program);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(crashed);
    std::set_terminate(endBadly);
    _set_purecall_handler(endBadly);
    _set_invalid_parameter_handler([](const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) { endBadly(); });
    auto why = unsupportedReason(windowsInfo());
    if (why) { logError(L"{}", *why); if (!o.quiet) MessageBoxW(nullptr, why->c_str(), L"WinCore", MB_ICONINFORMATION); return false; }
    logInfo(L"{} {} started on {}{}", program, kVersion, windowsInfo().name(), elevated() ? L", as administrator" : L"");
    return true;
}

Handle claimProgram(const std::wstring& name) { Handle h(CreateMutexW(nullptr, FALSE, sessionName(L"Running-" + name).c_str())); if (GetLastError() == ERROR_ALREADY_EXISTS) h.reset(); return h; }
bool programRunning(const std::wstring& name) { return (bool)Handle(OpenMutexW(SYNCHRONIZE, FALSE, sessionName(L"Running-" + name).c_str())); }
UINT quitMessage() { static const UINT m = RegisterWindowMessageW(L"WinCore.Quit"); return m; }
void askToQuit(DWORD pid) { EnumWindows([](HWND h, LPARAM l) -> BOOL { DWORD p = 0; GetWindowThreadProcessId(h, &p); if (p == (DWORD)l) PostMessageW(h, quitMessage(), 0, 0); return TRUE; }, (LPARAM)pid); }
std::wstring quoteArg(std::wstring_view a) {
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) return std::wstring(a);
    std::wstring r = L"\"";
    for (size_t i = 0;; ++i) {
        size_t slashes = 0;
        while (i < a.size() && a[i] == L'\\') { ++i; ++slashes; }
        if (i == a.size()) { r.append(slashes * 2, L'\\'); break; }
        if (a[i] == L'"') r.append(slashes * 2 + 1, L'\\'); else r.append(slashes, L'\\');
        r += a[i];
    }
    return r + L'"';
}
Result<Handle> runProgram(const std::wstring& exe, const std::vector<std::wstring>& args, DWORD flags, const std::wstring& folder) {
    std::wstring cmd = quoteArg(exe);
    for (auto& a : args) cmd += L' ' + quoteArg(a);
    STARTUPINFOW s{sizeof s}; PROCESS_INFORMATION p{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, folder.empty() ? nullptr : folder.c_str(), &s, &p)) return fail(L"Could not start the program");
    CloseHandle(p.hThread);
    return Handle(p.hProcess);
}
Status openWithShell(const std::wstring& target, const std::wstring& args, const wchar_t* verb, HWND owner) {
    SHELLEXECUTEINFOW i{sizeof i}; i.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI; i.hwnd = owner; i.lpVerb = verb; i.lpFile = target.c_str();
    i.lpParameters = args.empty() ? nullptr : args.c_str(); i.nShow = SW_SHOWNORMAL;
    auto dir = target.size() > 2 && target[1] == L':' ? parentOf(target) : std::wstring(); if (!dir.empty()) i.lpDirectory = dir.c_str();
    if (!ShellExecuteExW(&i)) { DWORD e = GetLastError(); if (e == ERROR_CANCELLED) return {}; return fail(L"Windows could not open it", e); }
    return {};
}
std::vector<std::wstring> commandArgs() {
    int n = 0; LocalMem m(CommandLineToArgvW(GetCommandLineW(), &n)); auto** a = static_cast<PWSTR*>(m.get());
    return a && n > 1 ? std::vector<std::wstring>(a + 1, a + n) : std::vector<std::wstring>();
}

Sha256::Sha256() { BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h_, nullptr, 0, nullptr, 0, 0); }
Sha256::~Sha256() { if (h_) BCryptDestroyHash(h_); }
void Sha256::add(const void* d, size_t n) {
    for (auto* p = static_cast<const UCHAR*>(d); n;) { ULONG c = (ULONG)std::min<size_t>(n, 1u << 30); BCryptHashData(h_, const_cast<PUCHAR>(p), c, 0); p += c; n -= c; }
}
std::string Sha256::finish() { UCHAR o[32]{}; BCryptFinishHash(h_, o, 32, 0); return hex(o, 32); }
std::string sha256(std::string_view d) { Sha256 s; s.add(d.data(), d.size()); return s.finish(); }
Result<std::string> sha256File(const std::wstring& path, const std::function<bool(uint64_t)>& progress) {
    Handle f(CreateFileW(longPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!f) return fail(L"Could not open the file");
    std::vector<char> b(1 << 20); Sha256 s;
    for (uint64_t total = 0;;) {
        DWORD n = 0;
        if (!ReadFile(f.get(), b.data(), (DWORD)b.size(), &n, nullptr)) return fail(L"Could not read the file");
        if (!n) return s.finish();
        s.add(b.data(), n); total += n;
        if (progress && !progress(total)) return fail(L"Stopped", ERROR_CANCELLED);
    }
}

using BKey = Unique<BCryptDestroyKey, BCRYPT_KEY_HANDLE>;
static std::vector<uint8_t> digest(std::string_view d) { return *unhex(sha256(d)); }
Result<KeyPair> makeKeyPair() {
    BKey k; KeyPair p;
    if (BCryptGenerateKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, k.put(), 256, 0) || BCryptFinalizeKeyPair(k.get(), 0)) return failWith(L"Windows could not create a key");
    auto out = [&](const wchar_t* type) { UCHAR b[256]; ULONG n = 0; std::string h; if (!BCryptExportKey(k.get(), nullptr, type, b, sizeof b, &n, 0)) h = hex(b, n); SecureZeroMemory(b, sizeof b); return h; };
    p.publicKey = out(BCRYPT_ECCPUBLIC_BLOB); p.privateKey = out(BCRYPT_ECCPRIVATE_BLOB);
    if (p.publicKey.empty() || p.privateKey.empty()) return failWith(L"Windows could not export the key");
    return p;
}
Result<std::string> sign(std::string_view data, const std::string& priv) {
    auto b = unhex(priv); BKey k;
    if (!b || BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPRIVATE_BLOB, k.put(), b->data(), (ULONG)b->size(), 0)) return failWith(L"Not a valid private key");
    auto h = digest(data); UCHAR s[64]; ULONG n = 0;
    if (BCryptSignHash(k.get(), nullptr, h.data(), (ULONG)h.size(), s, sizeof s, &n, 0)) return failWith(L"Windows could not sign the data");
    return hex(s, n);
}
bool verifySignature(std::string_view data, const std::string& sig, const std::string& pub) {
    auto b = unhex(pub), s = unhex(sig); BKey k;
    if (!b || b->empty() || !s || s->size() != 64) return false;
    if (BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPUBLIC_BLOB, k.put(), b->data(), (ULONG)b->size(), 0)) return false;
    auto h = digest(data);
    return BCryptVerifySignature(k.get(), nullptr, h.data(), (ULONG)h.size(), s->data(), (ULONG)s->size(), 0) == 0;
}
}
