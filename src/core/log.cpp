#include "log.h"
#include "fs.h"
#include "text.h"
#include <mutex>
namespace wc {
static std::mutex gLock;
static std::wstring gFile;
static constexpr int64_t kMax = 512 * 1024;

std::wstring logFolder() { return join(dataDir(), L"logs"); }
void logOpen(const std::wstring& program) {
    std::scoped_lock l(gLock);
    if (makeFolders(logFolder())) gFile = join(logFolder(), program + L".log");
}
void logLine(const wchar_t* level, const std::wstring& text) {
    std::scoped_lock l(gLock);
    if (gFile.empty()) return;
    // FILE_APPEND_DATA makes each write land at the end, also when two programs share a file.
    Handle f(CreateFileW(gFile.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    auto line = utf8(std::format(L"{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03} {} [{}] {}\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, level, GetCurrentProcessId(), text));
    DWORD n; WriteFile(f.get(), line.data(), (DWORD)line.size(), &n, nullptr);
    LARGE_INTEGER sz;
    if (GetFileSizeEx(f.get(), &sz) && sz.QuadPart > kMax) { f.reset(); MoveFileExW(gFile.c_str(), (gFile + L".old").c_str(), MOVEFILE_REPLACE_EXISTING); }
}
}
