#include "test.h"
#include "core/log.h"
#include <crtdbg.h>
#include <objbase.h>
#include <chrono>
#include <cstring>
namespace test {
static int gFails = 0;
static std::wstring gRoot, gFolder;
std::vector<Case>& cases() { static std::vector<Case> c; return c; }
void failed(const char* file, int line, const std::string& what) { ++gFails; std::cout << "    FAILED " << file << ":" << line << "  " << what << "\n"; }
std::wstring folder() { return gFolder; }
}
// Runs all tests whose name contains the first argument. A Debug build also fails a test that leaks memory.
int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "--fail")) return 7;
    if (argc > 1 && !strcmp(argv[1], "version")) { std::cout << wc::readFile(wc::join(wc::exeFolder(), L"version.txt")).value_or("?"); return 0; }
    if (argc > 1 && !strcmp(argv[1], "--wait")) { Sleep(60000); return 0; }   // a program for other tests to work on
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE); _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_FILE); _CrtSetReportFile(_CRT_WARN, _CRTDBG_FILE_STDERR);
    SetConsoleOutputCP(CP_UTF8);
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    test::gRoot = wc::tempFolder(L"wincore-tests");
    SetEnvironmentVariableW(L"WINCORE_DATA_DIR", wc::join(test::gRoot, L"data").c_str());   // never the user's real settings
    wc::logOpen(L"tests");
    int run = 0, bad = 0;
    for (auto& c : test::cases()) {
        if (argc > 1 && !strstr(c.name, argv[1])) continue;
        test::gFolder = wc::join(test::gRoot, wc::wide(c.name));
        (void)wc::makeFolders(test::gFolder);
        int before = test::gFails; auto t = std::chrono::steady_clock::now();
        c.fn();   // once for one-time set-up such as caches, then again to look for leaks
#ifdef _DEBUG
        if (before == test::gFails) {
            _CrtMemState a, b, d; _CrtMemCheckpoint(&a);
            (void)wc::removeTree(test::gFolder); (void)wc::makeFolders(test::gFolder);
            c.fn();
            _CrtMemCheckpoint(&b);
            if (_CrtMemDifference(&d, &a, &b) && d.lSizes[_NORMAL_BLOCK] > 0) {
                // Windows and the runtime cache things on later calls too; only growth that repeats is a leak.
                size_t first = d.lSizes[_NORMAL_BLOCK]; _CrtMemCheckpoint(&a);
                (void)wc::removeTree(test::gFolder); (void)wc::makeFolders(test::gFolder);
                c.fn(); _CrtMemCheckpoint(&b);
                if (_CrtMemDifference(&d, &a, &b) && d.lSizes[_NORMAL_BLOCK] > 0)
                    test::failed(c.name, 0, "leaks memory: " + std::to_string(first) + " then " + std::to_string(d.lSizes[_NORMAL_BLOCK]) + " bytes");
            }
        }
#endif
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count();
        bool ok = before == test::gFails; ++run; bad += !ok;
        std::cout << (ok ? "ok    " : "FAIL  ") << c.name << "  (" << ms << " ms)\n" << std::flush;
    }
    (void)wc::removeTree(test::gRoot);
    std::cout << run - bad << " of " << run << " tests passed\n";
    CoUninitialize();
    return bad || !run;
}
