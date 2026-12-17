#include "fs.h"
#include "text.h"
#include <shlobj.h>
#include <algorithm>
#include <format>
namespace wc {
std::wstring join(std::wstring_view d, std::wstring_view n) {
    std::wstring r(d);
    if (!r.empty() && r.back() != L'\\' && r.back() != L'/') r += L'\\';
    return r.append(n);
}
std::wstring parentOf(std::wstring_view p) {
    while (p.size() > 3 && p.back() == L'\\') p.remove_suffix(1);
    if (p.size() <= 3 && p.size() >= 2 && p[1] == L':') return {};
    size_t i = p.rfind(L'\\');
    if (i == std::wstring_view::npos) return {};
    if (p.starts_with(L"\\\\")) {   // \\server\share is a root
        size_t a = p.find(L'\\', 2);
        if (a == std::wstring_view::npos || i <= a) return {};
        return std::wstring(p.substr(0, i));
    }
    return std::wstring(p.substr(0, i == 2 && p[1] == L':' ? 3 : i));
}
std::wstring nameOf(std::wstring_view p) {
    while (p.size() > 3 && p.back() == L'\\') p.remove_suffix(1);
    size_t i = p.rfind(L'\\');
    return i == std::wstring_view::npos || i + 1 == p.size() ? std::wstring(p) : std::wstring(p.substr(i + 1));
}
std::wstring extOf(std::wstring_view p) {
    size_t s = p.rfind(L'\\'); if (s != std::wstring_view::npos) p.remove_prefix(s + 1);
    size_t d = p.rfind(L'.');
    return d == std::wstring_view::npos || d + 1 == p.size() ? std::wstring() : lower(p.substr(d + 1));
}
std::wstring longPath(std::wstring_view p) {
    if (p.starts_with(L"\\\\?\\") || p.starts_with(L"\\\\.\\")) return std::wstring(p);
    std::wstring s(p);
    for (auto& c : s) if (c == L'/') c = L'\\';
    // Windows does not resolve "." and ".." behind the \\?\ prefix, so do it first.
    if (s.find(L"\\..\\") != std::wstring::npos || s.find(L"\\.\\") != std::wstring::npos || s.ends_with(L"\\..")) s = fullPath(s);
    if (s.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + s.substr(2);
    if (s.size() >= 3 && s[1] == L':' && s[2] == L'\\') return L"\\\\?\\" + s;
    return s;
}
std::wstring fullPath(const std::wstring& p) {
    DWORD n = GetFullPathNameW(p.c_str(), 0, nullptr, nullptr);
    if (!n) return p;
    std::wstring r(n, 0);
    r.resize(GetFullPathNameW(p.c_str(), n, r.data(), nullptr));
    while (r.size() > 3 && r.back() == L'\\') r.pop_back();
    return r;
}
bool isInside(std::wstring_view p, std::wstring_view f) {
    while (!f.empty() && f.back() == L'\\') f.remove_suffix(1);
    return !f.empty() && istarts(p, f) && (p.size() == f.size() || p[f.size()] == L'\\');
}
bool exists(const std::wstring& p) { return GetFileAttributesW(longPath(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
bool isFolder(const std::wstring& p) { DWORD a = GetFileAttributesW(longPath(p).c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
Status makeFolders(const std::wstring& p) {
    if (p.empty() || isFolder(p)) return {};
    if (auto up = parentOf(p); !up.empty()) if (auto r = makeFolders(up); !r) return r;
    if (!CreateDirectoryW(longPath(p).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return fail(L"Could not create a folder");
    return {};
}
Status removeTree(const std::wstring& p) {
    DWORD a = GetFileAttributesW(longPath(p).c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return {};
    if (a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(longPath(p).c_str(), a & ~FILE_ATTRIBUTE_READONLY);
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) { if (!DeleteFileW(longPath(p).c_str())) return fail(L"Could not delete a file"); return {}; }
    if (!(a & FILE_ATTRIBUTE_REPARSE_POINT)) {
        std::vector<std::wstring> names;
        listFolder(p, [&](const DirEntry& e) { names.emplace_back(e.name); return true; });
        for (auto& n : names) if (auto r = removeTree(join(p, n)); !r) return r;
    }
    if (!RemoveDirectoryW(longPath(p).c_str())) return fail(L"Could not delete a folder");
    return {};
}
std::wstring knownFolder(const GUID& id) { ComMem p; return SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, p.put())) ? std::wstring(p.get()) : std::wstring(); }
std::wstring exePath() {
    std::wstring s(512, 0);
    for (;;) { DWORD n = GetModuleFileNameW(nullptr, s.data(), (DWORD)s.size()); if (n < s.size()) { s.resize(n); return s; } s.resize(s.size() * 2); }
}
std::wstring exeFolder() { return parentOf(exePath()); }
std::wstring dataDir() {
    static const std::wstring dir = [] {
        wchar_t b[1024]; DWORD n = GetEnvironmentVariableW(L"WINCORE_DATA_DIR", b, 1024);
        return n && n < 1024 ? fullPath(std::wstring(b, n)) : join(knownFolder(FOLDERID_LocalAppData), L"WinCore");
    }();
    return dir;
}
std::wstring tempFolder(std::wstring_view prefix) {
    wchar_t t[MAX_PATH + 1]; GetTempPathW(MAX_PATH + 1, t);
    for (int i = 0; i < 100; ++i) {
        GUID g{}; (void)CoCreateGuid(&g);
        auto p = join(fullPath(t), std::format(L"{}-{:08x}{:04x}", prefix, g.Data1, g.Data2));
        if (CreateDirectoryW(p.c_str(), nullptr)) return p;
    }
    return {};
}

Result<std::string> readFile(const std::wstring& p, uint64_t maxBytes) {
    Handle f(CreateFileW(longPath(p).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    LARGE_INTEGER sz;
    if (!f || !GetFileSizeEx(f.get(), &sz)) return fail(L"Could not open the file");
    if ((uint64_t)sz.QuadPart > maxBytes) return fail(L"The file is too large", ERROR_FILE_TOO_LARGE);
    std::string s((size_t)sz.QuadPart, 0); size_t at = 0;
    while (at < s.size()) {
        DWORD n = 0;
        if (!ReadFile(f.get(), s.data() + at, (DWORD)std::min<size_t>(s.size() - at, 1 << 24), &n, nullptr)) return fail(L"Could not read the file");
        if (!n) break;
        at += n;
    }
    s.resize(at);
    return s;
}
Status writeFileAtomic(const std::wstring& path, std::string_view data) { return writeFileAtomic(path, {data}, true); }
Status writeFileAtomic(const std::wstring& path, std::initializer_list<std::string_view> parts, bool durable) {
    if (auto r = makeFolders(parentOf(path)); !r) return r;
    auto tmp = std::format(L"{}.{}.{}.tmp", longPath(path), GetCurrentProcessId(), GetCurrentThreadId());
    {
        Handle f(CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!f) return fail(L"Could not create a temporary file");
        DWORD n = 0; bool ok = true;
        for (auto data : parts) for (size_t at = 0; ok && at < data.size(); at += n) ok = WriteFile(f.get(), data.data() + at, (DWORD)std::min<size_t>(data.size() - at, 1 << 24), &n, nullptr) && n;
        if (!ok || (durable && !FlushFileBuffers(f.get()))) { DWORD e = GetLastError(); f.reset(); DeleteFileW(tmp.c_str()); return fail(L"Could not write the file", e); }
    }
    for (int i = 0;; ++i) {   // antivirus and indexers can hold the old file open for a moment
        if (MoveFileExW(tmp.c_str(), longPath(path).c_str(), MOVEFILE_REPLACE_EXISTING | (durable ? MOVEFILE_WRITE_THROUGH : 0u))) return {};
        DWORD e = GetLastError();
        if (i == 20 || (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION)) { DeleteFileW(tmp.c_str()); return fail(L"Could not replace the file", e); }
        Sleep(25);
    }
}

static DWORD listWithFind(const std::wstring& path, const std::function<bool(const DirEntry&)>& fn) {
    WIN32_FIND_DATAW d;
    FindHandle h(FindFirstFileExW(longPath(join(path, L"*")).c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH));
    if (!h) { DWORD e = GetLastError(); return e == ERROR_FILE_NOT_FOUND ? 0 : e; }
    do {
        std::wstring_view n(d.cFileName);
        if (n == L"." || n == L"..") continue;
        DirEntry e; e.name = n; e.attributes = d.dwFileAttributes; e.created = d.ftCreationTime; e.modified = d.ftLastWriteTime;
        if (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) e.reparseTag = d.dwReserved0;
        if (!e.folder()) e.size = e.allocated = (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow;
        if (!fn(e)) return 0;
    } while (FindNextFileW(h.get(), &d));
    DWORD e = GetLastError();
    return e == ERROR_NO_MORE_FILES ? 0 : e;
}
DWORD listFolder(const std::wstring& path, const std::function<bool(const DirEntry&)>& fn) {
    Handle h(CreateFileW(longPath(path).c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!h) return GetLastError();
    constexpr DWORD kSize = 64 * 1024;
    thread_local std::vector<std::unique_ptr<uint64_t[]>> pool;   // reused buffers, one per nesting level
    std::unique_ptr<uint64_t[]> buf;
    if (pool.empty()) buf = std::make_unique_for_overwrite<uint64_t[]>(kSize / 8);
    else { buf = std::move(pool.back()); pool.pop_back(); }
    ScopeExit give([&] { if (pool.size() < 4) pool.push_back(std::move(buf)); });
    for (bool first = true;; first = false) {
        if (!GetFileInformationByHandleEx(h.get(), first ? FileFullDirectoryRestartInfo : FileFullDirectoryInfo, buf.get(), kSize)) {
            DWORD e = GetLastError();
            if (e == ERROR_NO_MORE_FILES || (first && e == ERROR_FILE_NOT_FOUND)) return 0;
            // Some network and virtual drives do not offer this call.
            if (first && (e == ERROR_INVALID_PARAMETER || e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_FUNCTION || e == ERROR_INVALID_LEVEL)) return listWithFind(path, fn);
            return e;
        }
        for (auto* p = reinterpret_cast<const uint8_t*>(buf.get());;) {
            auto* i = reinterpret_cast<const FILE_FULL_DIR_INFO*>(p);
            std::wstring_view n(i->FileName, i->FileNameLength / sizeof(wchar_t));
            if (n != L"." && n != L"..") {
                DirEntry e; e.name = n; e.attributes = i->FileAttributes;
                if (e.attributes & FILE_ATTRIBUTE_REPARSE_POINT) e.reparseTag = i->EaSize;   // documented: holds the tag for reparse points
                e.created = {i->CreationTime.LowPart, (DWORD)i->CreationTime.HighPart};
                e.modified = {i->LastWriteTime.LowPart, (DWORD)i->LastWriteTime.HighPart};
                if (!e.folder()) { e.size = (uint64_t)i->EndOfFile.QuadPart; e.allocated = (uint64_t)i->AllocationSize.QuadPart; }
                if (!fn(e)) return 0;
            }
            if (!i->NextEntryOffset) break;
            p += i->NextEntryOffset;
        }
    }
}
}  // namespace wc
