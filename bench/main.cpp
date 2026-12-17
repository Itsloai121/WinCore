// Measures WinCore and what Windows Explorer uses for the same job, on the same files, in turns.
//   bench <work folder> [quick] [index] [only <text>]      results go to the screen as a Markdown table; only: rows with this text
// Explorer copies and deletes through IFileOperation and lists folders through the shell's IShellFolder, so those are
// measured directly: the same engine, without Explorer's window. Everything happens inside the work folder; "index"
// additionally reads the file names of all drives and changes nothing.
#include "core/fs.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/files/archive.h"
#include "engine/files/copy.h"
#include "engine/files/folder.h"
#include "engine/search/index.h"
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <format>
#include <iostream>
#include <random>
using namespace wc; using Microsoft::WRL::ComPtr;
static double seconds(const std::function<void()>& f) { auto t = std::chrono::steady_clock::now(); f(); return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); }
struct Series { std::vector<double> v; double median() const { auto s = v; std::ranges::sort(s); return s.empty() ? 0 : s[s.size() / 2]; } double low() const { return std::ranges::min(v); } double high() const { return std::ranges::max(v); } };
static void out(const std::wstring& s) { std::cout << utf8(s) << "\n" << std::flush; }
static std::wstring time(const Series& s) { auto one = [](double x) { return x < 1 ? std::format(L"{:.0f} ms", x * 1000) : std::format(L"{:.2f} s", x); }; return std::format(L"{} ({} to {})", one(s.median()), one(s.low()), one(s.high())); }
static void need(bool ok, const wchar_t* what) { if (!ok) { out(std::wstring(L"STOPPED: ") + what + L" did not give the right result, so no numbers are reported"); exit(1); } }

static void makeFiles(const std::wstring& root, int folders, int each, size_t size) {
    std::mt19937_64 r(42); std::string data(size, 0); for (int d = 0; d < folders; ++d) { auto f = join(root, std::format(L"folder {:03}", d)); (void)makeFolders(f); for (int i = 0; i < each; ++i) { for (size_t k = 0; k + 8 <= size; k += 8) { auto x = r(); memcpy(&data[k], &x, 8); } Handle h(CreateFileW(join(f, std::format(L"file {:04}.dat", i)).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr)); DWORD n; WriteFile(h.get(), data.data(), (DWORD)size, &n, nullptr); } }
}
static uint64_t countWinCore(const std::wstring& p) { uint64_t n = 0; std::vector<std::wstring> sub; listFolder(p, [&](const DirEntry& e) { ++n; if (e.folder() && !e.link()) sub.push_back(join(p, e.name)); return true; }); for (auto& s : sub) n += countWinCore(s); return n; }
static uint64_t countShell(IShellFolder* f) {   // asks for what a list of names, sizes and dates needs, like a folder window does
    uint64_t n = 0; ComPtr<IEnumIDList> e; if (f->EnumObjects(nullptr, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS | SHCONTF_INCLUDEHIDDEN, &e) != S_OK) return 0; PITEMID_CHILD i;
    while (e->Next(1, &i, nullptr) == S_OK) { ++n; WIN32_FIND_DATAW d; SHGetDataFromIDListW(f, i, SHGDFIL_FINDDATA, &d, sizeof d); if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { ComPtr<IShellFolder> s; if (SUCCEEDED(f->BindToObject(i, nullptr, IID_PPV_ARGS(&s)))) n += countShell(s.Get()); } CoTaskMemFree(i); } return n;
}
static uint64_t countExplorer(const std::wstring& p) { ComPtr<IShellItem> i; ComPtr<IShellFolder> f; return SUCCEEDED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(&i))) && SUCCEEDED(i->BindToHandler(nullptr, BHID_SFObject, IID_PPV_ARGS(&f))) ? countShell(f.Get()) : 0; }
static bool explorer(const std::wstring& from, const std::wstring& to, bool remove) {   // silent, so its progress window costs nothing
    ComPtr<IFileOperation> o; ComPtr<IShellItem> a, b; BOOL stopped = FALSE; if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&o))) || FAILED(SHCreateItemFromParsingName(from.c_str(), nullptr, IID_PPV_ARGS(&a)))) return false;
    o->SetOperationFlags(FOF_NO_UI | FOFX_EARLYFAILURE); if (remove) o->DeleteItem(a.Get(), nullptr); else { if (FAILED(SHCreateItemFromParsingName(to.c_str(), nullptr, IID_PPV_ARGS(&b)))) return false; o->CopyItem(a.Get(), b.Get(), nullptr, nullptr); } return SUCCEEDED(o->PerformOperations()) && SUCCEEDED(o->GetAnyOperationsAborted(&stopped)) && !stopped;
}
static bool wincore(const std::wstring& from, const std::wstring& to) { files::CopyProgress p; std::atomic<bool> stop{false}; return files::copyItems({from}, to, {}, p, stop).ok(); }
static DWORD runWindows(const wchar_t* tool, const std::vector<std::wstring>& a, const std::wstring& in) { wchar_t s[MAX_PATH]; GetSystemDirectoryW(s, MAX_PATH); auto p = runProgram(join(s, tool), a, CREATE_NO_WINDOW, in); DWORD c = 999; if (!p) return c; WaitForSingleObject(p->get(), INFINITE); GetExitCodeProcess(p->get(), &c); return c; }
static bool runTar(const std::vector<std::wstring>& a, const std::wstring& in) { return runWindows(L"tar.exe", a, in) == 0; }

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8); if (argc < 2) { out(L"bench <work folder> [quick] [index] [only <text>]"); return 1; } bool quick = false, index = false; std::wstring only; for (int i = 2; i < argc; ++i) { if (!wcscmp(argv[i], L"only") && i + 1 < argc) only = argv[++i]; quick |= !wcscmp(argv[i], L"quick"); index |= !wcscmp(argv[i], L"index"); }
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); auto work = join(fullPath(argv[1]), L"wincore-bench"); if (exists(work)) { out(L"The folder " + work + L" already exists. Remove it first."); return 1; } (void)makeFolders(work); ScopeExit tidy([&] { (void)removeTree(work); });
    int rounds = quick ? 2 : 5; auto target = join(work, L"to"); auto fresh = [&] { need((bool)removeTree(target), L"emptying the target"); (void)makeFolders(target); Sleep(quick ? 0 : 500); };
    auto versus = [&](const std::wstring& name, const std::function<bool()>& a, const std::function<bool()>& b) {   // takes turns, and the first one changes every round
        if (name.find(only) == name.npos) return; Series x, y; for (int r = 0; r < rounds; ++r) for (int k = 0; k < 2; ++k) { bool ours = (r + k) % 2 == 0; fresh(); bool ok = false; double t = seconds([&] { ok = ours ? a() : b(); }); need(ok, (ours ? L"WinCore: " + name : L"Windows: " + name).c_str()); (ours ? x : y).v.push_back(t); }
        double f = y.median() / x.median(); out(std::format(L"| {} | {} | {} | {} |", name, time(x), time(y), f >= 1.05 ? std::format(L"{:.1f}x faster", f) : f <= .95 ? std::format(L"{:.1f}x slower", 1 / f) : L"about the same")); };
    auto many = join(work, L"many"), big = join(work, L"big"); int folders = quick ? 10 : 50, each = 100; makeFiles(many, folders, each, 4096); (void)makeFolders(big); size_t mb = quick ? 64 : 1024; { std::mt19937_64 r(7); std::string d(1 << 20, 0); Handle h(CreateFileW(join(big, L"one.bin").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr)); for (size_t m = 0; m < mb; ++m) { for (size_t k = 0; k < d.size(); k += 8) { auto x = r(); memcpy(&d[k], &x, 8); } DWORD n; WriteFile(h.get(), d.data(), (DWORD)d.size(), &n, nullptr); } }
    uint64_t expected = (uint64_t)folders * each + folders; need(countWinCore(many) == expected && countExplorer(many) == expected, L"counting the test files"); auto complete = [&](const wchar_t* n) { return countWinCore(join(target, n)) >= (std::wstring_view(n) == L"many" ? expected : 1); };

    out(std::format(L"{} rounds each, in turns. Median (fastest to slowest).\n", rounds)); out(L"| Work | WinCore | Windows | Difference |\n|---|---|---|---|");
    versus(std::format(L"List {} files in {} folders, 20 times", formatCount(folders * each), folders), [&] { for (int i = 0; i < 20; ++i) if (countWinCore(many) != expected) return false; return true; }, [&] { for (int i = 0; i < 20; ++i) if (countExplorer(many) != expected) return false; return true; });
    versus(std::format(L"Copy {} files of 4 KB", formatCount(folders * each)), [&] { return wincore(many, target) && complete(L"many"); }, [&] { return explorer(many, target, false) && complete(L"many"); });
    versus(std::format(L"The same copy (Windows: robocopy, 8 threads)"), [&] { return wincore(many, target) && complete(L"many"); }, [&] { return runWindows(L"robocopy.exe", {many, join(target, L"many"), L"/E", L"/MT:8", L"/NFL", L"/NDL", L"/NJH", L"/NJS", L"/NP"}, work) < 8 && complete(L"many"); });
    versus(std::format(L"Copy one file of {}", formatBytes(mb << 20)), [&] { return wincore(join(big, L"one.bin"), target); }, [&] { return explorer(join(big, L"one.bin"), target, false); });
    auto zip = join(work, L"many.zip"); { files::CopyProgress p; std::atomic<bool> stop{false}; need(files::createArchive(zip, {many}, p, stop).ok(), L"making the ZIP"); }
    versus(std::format(L"Make a ZIP of {} files (Windows: tar.exe)", formatCount(folders * each)), [&] { files::CopyProgress p; std::atomic<bool> stop{false}; return files::createArchive(join(target, L"a.zip"), {many}, p, stop).ok(); }, [&] { return runTar({L"-a", L"-cf", join(target, L"a.zip"), L"many"}, work); });
    versus(std::format(L"Unpack that ZIP (Windows: tar.exe)"), [&] { files::CopyProgress p; std::atomic<bool> stop{false}; return files::extractArchive(zip, target, {}, p, stop).ok() && complete(L"many"); }, [&] { return runTar({L"-xf", zip, L"-C", target}, work) && complete(L"many"); });

    if (index) {
        std::atomic<bool> stop{false}; auto rules = search::Rules::make({}, {}, true); search::Index i; PROCESS_MEMORY_COUNTERS_EX a{}, b{}; a.cb = b.cb = sizeof a; auto mem = [](PROCESS_MEMORY_COUNTERS_EX& m) { GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&m, sizeof m); }; mem(a); double first = seconds([&] { i.scan(rules, stop, false); }); mem(b); double again = seconds([&] { search::Index j; j.scan(rules, stop, false); });
        auto file = join(work, L"index"); double save = seconds([&] { need((bool)i.save(file, 1), L"saving the index"); }), load = seconds([&] { search::Index j; need((bool)j.load(file, 1), L"loading the index"); }); std::vector<double> t; for (int r = 0; r < 20; ++r) for (auto* q : {L"report", L"a", L"*.dll", L"ext:jpg size:>1mb", L"win sys", L"zzqx", L"type:video", L"readme.md", L"in:C:\\Windows driver", L"\x0645\x0644\x0641"}) { auto p = search::parse(q); t.push_back(seconds([&] { (void)i.find(p, 100); })); } std::ranges::sort(t);
        out(std::format(L"\nSearch index of all drives, hidden files included: {} files and folders.\n", formatCount(i.count()))); out(L"| What | Result |\n|---|---|"); out(std::format(L"| Read all names, first time | {:.1f} s |\n| Read all names, right after that | {:.1f} s |\n| Memory of the index | {} |\n| Save to disk | {:.0f} ms |\n| Load from disk | {:.0f} ms |", first, again, formatBytes(b.PrivateUsage - a.PrivateUsage), save * 1000, load * 1000)); out(std::format(L"| One search (200 searches of 10 kinds) | {:.1f} ms in the middle, {:.1f} ms slowest |", t[t.size() / 2] * 1000, t.back() * 1000));
    }
    CoUninitialize(); return 0;
}
