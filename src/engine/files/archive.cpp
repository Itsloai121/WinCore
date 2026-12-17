#include "archive.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "shell.h"
#include <archive.h>
#include <archive_entry.h>
#include <clocale>
#include <algorithm>
#include <format>
#include <unordered_set>
namespace wc::files {
namespace {
struct FreeRead { void operator()(archive* a) const { archive_read_free(a); } };
struct FreeWrite { void operator()(archive* a) const { archive_write_free(a); } };
struct FreeEntry { void operator()(archive_entry* e) const { archive_entry_free(e); } };
using Reader = std::unique_ptr<archive, FreeRead>; using Writer = std::unique_ptr<archive, FreeWrite>; using Entry = std::unique_ptr<archive_entry, FreeEntry>;
Error problem(archive* a, const wchar_t* what) { const char* s = archive_error_string(a); return Error{0, std::wstring(what) + (s ? L" (" + wide(s) + L")" : L"")}; }
Result<Reader> openArchive(const std::wstring& file) {
    Reader a(archive_read_new()); archive_read_support_format_zip(a.get()); archive_read_support_format_7zip(a.get()); archive_read_support_filter_none(a.get());
    if (archive_read_open_filename_w(a.get(), longPath(file).c_str(), 1 << 18) != ARCHIVE_OK) return std::unexpected(problem(a.get(), L"This archive cannot be opened"));
    return a;
}
std::wstring entryName(archive_entry* e) {
    if (auto* w = archive_entry_pathname_w(e)) return w;
    if (auto* u = archive_entry_pathname_utf8(e)) return wide(u);
    auto* r = archive_entry_pathname(e); return r ? wide(r) : L"";
}
FILETIME toFileTime(int64_t s) { uint64_t t = (uint64_t)(s + 11644473600ll) * 10000000ull; return {(DWORD)t, (DWORD)(t >> 32)}; }
int64_t fromFileTime(const FILETIME& f) { return (int64_t)(((uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime) / 10000000ull) - 11644473600ll; }
bool wanted(const std::vector<std::wstring>& only, const std::wstring& p) { return only.empty() || std::ranges::any_of(only, [&](auto& o) { return iequals(o, p) || (p.size() > o.size() && p[o.size()] == L'\\' && istarts(p, o)); }); }
}
bool isArchive(std::wstring_view p) { auto e = extOf(p); return e == L"zip" || e == L"7z"; }
std::optional<std::wstring> safeEntryPath(std::wstring_view raw) {
    std::wstring s(raw); std::ranges::replace(s, L'/', L'\\');
    if (s.empty() || s.front() == L'\\') return {};
    std::wstring out;
    for (auto& part : split(s, L'\\')) {   // empty parts ("a//b") are dropped
        if (part == L".") continue;
        if (!badName(part).empty()) return {};   // "..", "C:", "file:stream", "con", endings with dots
        out += (out.empty() ? L"" : L"\\") + part;
    }
    if (out.empty() || out.size() > 30000) return {};
    return out;
}
Result<std::vector<ArchiveItem>> listArchive(const std::wstring& file, const std::atomic<bool>& stop) {
    auto a = openArchive(file); if (!a) return std::unexpected(a.error());
    std::vector<ArchiveItem> v; archive_entry* e;
    for (int r; !stop && (r = archive_read_next_header(a->get(), &e)) != ARCHIVE_EOF;) {
        if (r < ARCHIVE_WARN) return std::unexpected(problem(a->get(), L"This archive is damaged"));
        auto n = entryName(e); std::ranges::replace(n, L'/', L'\\'); while (!n.empty() && n.back() == L'\\') n.pop_back();
        if (!n.empty()) v.push_back({n, (uint64_t)std::max<int64_t>(0, archive_entry_size(e)), toFileTime(archive_entry_mtime(e)), archive_entry_filetype(e) == AE_IFDIR});
    }
    return v;
}
CopyResult extractArchive(const std::wstring& file, const std::wstring& toFolder, const ExtractOptions& o, CopyProgress& p, const std::atomic<bool>& stop) {
    CopyResult r; auto bad = [&](const std::wstring& n, Error e) { if (e.code == ERROR_ACCESS_DENIED) r.denied = true; r.failed.push_back({n, std::move(e)}); };
    { auto l = listArchive(file, stop); if (!l) { bad(file, l.error()); return r; } for (auto& i : *l) if (!i.folder && wanted(o.only, i.path)) { ++p.totalFiles; p.totalBytes += i.size; } }
    p.counting = false;
    auto a = openArchive(file); if (!a) { bad(file, a.error()); return r; }
    if (auto m = makeFolders(toFolder); !m) { bad(toFolder, m.error()); return r; }
    std::string mark; if (auto z = readFile(file + L":Zone.Identifier", 64 << 10)) mark = *z;
    std::optional<Conflict> always; std::vector<std::pair<std::wstring, FILETIME>> dates; archive_entry* e; std::vector<char> unused; uint32_t serial = 0; uint64_t sinceCheck = 0;
    auto room = [&] { ULARGE_INTEGER f{}; return !GetDiskFreeSpaceExW(toFolder.c_str(), &f, nullptr, nullptr) || f.QuadPart > o.keepFree; };
    for (int h; !stop && (h = archive_read_next_header(a->get(), &e)) != ARCHIVE_EOF;) {
        if (h < ARCHIVE_WARN) { bad(file, problem(a->get(), L"This archive is damaged")); break; }
        auto raw = entryName(e), shown = raw; std::ranges::replace(shown, L'/', L'\\'); while (!shown.empty() && shown.back() == L'\\') shown.pop_back();
        if (!wanted(o.only, shown)) continue;
        auto type = archive_entry_filetype(e); auto safe = safeEntryPath(shown);
        if (!safe) { bad(raw, {0, L"The archive wants to write outside the folder or uses a forbidden name, so this was left out"}); continue; }
        auto to = join(toFolder, *safe); FILETIME when = toFileTime(archive_entry_mtime(e)); bool dated = archive_entry_mtime_is_set(e);
        if (type == AE_IFDIR) { if (auto m = makeFolders(to); !m) bad(raw, m.error()); else if (dated) dates.emplace_back(to, when); continue; }
        if (type != AE_IFREG || archive_entry_hardlink_w(e)) { bad(raw, {0, L"Links inside archives are left out for safety"}); continue; }
        if (archive_entry_is_data_encrypted(e)) { bad(raw, {0, L"This file is protected with a password, which WinCore cannot open"}); continue; }
        // A link that an earlier program left in the target folder must not redirect us either.
        bool through = false; for (auto d = parentOf(to); isInside(d, toFolder) && !iequals(d, toFolder); d = parentOf(d)) { DWORD at = GetFileAttributesW(longPath(d).c_str()); if (at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_REPARSE_POINT)) through = true; }
        if (through) { bad(raw, {0, L"The way there goes through a link, so this was left out"}); continue; }
        if (auto m = makeFolders(parentOf(to)); !m) { bad(raw, m.error()); continue; }
        bool replace = false;
        if (exists(to)) {
            bool all = false; Conflict c = isFolder(to) ? Conflict::Skip : always ? *always : o.ask ? o.ask(join(file, shown), to, all) : Conflict::Skip;
            if (all) always = c;
            if (c == Conflict::Stop) { r.cancelled = true; break; }
            if (c == Conflict::Skip) { ++r.skipped; ++p.files; continue; }
            if (c == Conflict::KeepBoth) to = freeName(to); else replace = true;
        }
        p.setCurrent(shown); auto tmp = join(parentOf(to), std::format(L".~wincore-{}-x{}.part", GetCurrentProcessId(), ++serial)); uint64_t got = 0; bool good = true;
        {
            Handle f(CreateFileW(longPath(tmp).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (!f) { bad(raw, {GetLastError(), L"Could not be written"}); continue; }
            const void* b; size_t n; la_int64_t at;
            for (int d; (d = archive_read_data_block(a->get(), &b, &n, &at)) != ARCHIVE_EOF;) {
                if (d < ARCHIVE_WARN) { bad(raw, problem(a->get(), L"This file is damaged inside the archive")); good = false; break; }
                if ((sinceCheck += n) > (64ull << 20) || got == 0) { sinceCheck = 0; if (!room()) { bad(raw, {ERROR_DISK_FULL, L"The drive is almost full, so extracting stopped"}); good = false; r.cancelled = true; break; } }
                LARGE_INTEGER pos; pos.QuadPart = at; DWORD w = 0; bool okWrite = (uint64_t)at == got || SetFilePointerEx(f.get(), pos, nullptr, FILE_BEGIN);
                for (size_t k = 0; okWrite && k < n; k += w) okWrite = WriteFile(f.get(), (const char*)b + k, (DWORD)std::min<size_t>(n - k, 1 << 24), &w, nullptr) && w;
                if (!okWrite) { bad(raw, {GetLastError(), L"Could not be written"}); good = false; break; }
                got = (uint64_t)at + n; p.bytes += n;
                if (stop) { good = false; break; }
            }
            if (good && dated) SetFileTime(f.get(), nullptr, nullptr, &when);
        }
        if (good && !mark.empty()) { Handle z(CreateFileW((longPath(tmp) + L":Zone.Identifier").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr)); DWORD w; if (z) WriteFile(z.get(), mark.data(), (DWORD)mark.size(), &w, nullptr); if (dated) { Handle f(CreateFileW(longPath(tmp).c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)); if (f) SetFileTime(f.get(), nullptr, nullptr, &when); } }
        if (good && !MoveFileExW(longPath(tmp).c_str(), longPath(to).c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0)) { bad(raw, {GetLastError(), L"Could not be given its name"}); good = false; }
        if (!good) { DeleteFileW(longPath(tmp).c_str()); if (r.cancelled) break; continue; }
        ++r.files; ++p.files; r.bytes += got;
    }
    for (size_t i = dates.size(); i-- > 0;) { Handle f(CreateFileW(longPath(dates[i].first).c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr)); if (f) SetFileTime(f.get(), nullptr, nullptr, &dates[i].second); }
    if (stop) r.cancelled = true;
    logInfo(L"Extract: {} files, {}, {} skipped, {} left out{}", r.files, formatBytes(r.bytes), r.skipped, r.failed.size(), r.cancelled ? L", stopped" : L"");
    return r;
}
CopyResult createArchive(const std::wstring& file, const std::vector<std::wstring>& items, CopyProgress& p, const std::atomic<bool>& stop) {
    CopyResult r; auto bad = [&](const std::wstring& n, Error e) { r.failed.push_back({n, std::move(e)}); };
    struct Item { std::wstring from, name; uint64_t size; FILETIME modified; bool folder; }; std::vector<Item> all;
    for (auto& raw : items) {
        auto f = fullPath(raw); WIN32_FILE_ATTRIBUTE_DATA a{};
        if (!GetFileAttributesExW(longPath(f).c_str(), GetFileExInfoStandard, &a)) { bad(f, {GetLastError(), L"Could not be read"}); continue; }
        size_t at = all.size(); all.push_back({f, nameOf(f), (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow, a.ftLastWriteTime, (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
        for (; at < all.size() && !stop; ++at) if (all[at].folder) { auto d = all[at];
            if (DWORD e = listFolder(d.from, [&](const DirEntry& x) { if (!x.link() && !iequals(join(d.from, x.name), file)) all.push_back({join(d.from, x.name), d.name + L"\\" + std::wstring(x.name), x.size, x.modified, x.folder()}); return !stop; })) bad(d.from, {e, L"This folder could not be read"}); }
    }
    for (auto& i : all) if (!i.folder) { ++p.totalFiles; p.totalBytes += i.size; }
    p.counting = false;
    auto tmp = join(parentOf(file), std::format(L".~wincore-{}-c.part", GetCurrentProcessId())); bool whole = true;
    {
        Writer a(archive_write_new()); bool zip = extOf(file) == L"zip";
        if (zip) { archive_write_set_format_zip(a.get()); archive_write_set_format_option(a.get(), "zip", "hdrcharset", "UTF-8"); } else archive_write_set_format_7zip(a.get());
        if (archive_write_open_filename_w(a.get(), longPath(tmp).c_str()) != ARCHIVE_OK) { bad(file, problem(a.get(), L"The archive could not be made")); return r; }
        std::vector<char> b(1 << 18);
        for (auto& i : all) {
            if (stop) { whole = false; break; }
            auto n = i.name; std::ranges::replace(n, L'\\', L'/'); Handle f;
            if (!i.folder) { f = Handle(CreateFileW(longPath(i.from).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)); LARGE_INTEGER s; if (!f || !GetFileSizeEx(f.get(), &s)) { bad(i.from, {GetLastError(), L"Could not be read"}); continue; } i.size = (uint64_t)s.QuadPart; }
            Entry e(archive_entry_new()); archive_entry_copy_pathname_w(e.get(), n.c_str()); archive_entry_set_filetype(e.get(), i.folder ? AE_IFDIR : AE_IFREG); archive_entry_set_perm(e.get(), i.folder ? 0755 : 0644);
            archive_entry_set_size(e.get(), i.folder ? 0 : (la_int64_t)i.size); archive_entry_set_mtime(e.get(), fromFileTime(i.modified), 0);
            if (archive_write_header(a.get(), e.get()) < ARCHIVE_WARN) { bad(i.from, problem(a.get(), L"Could not be added")); whole = false; break; }
            if (i.folder) continue;
            p.setCurrent(i.from); uint64_t left = i.size;
            while (left && whole) {   // exactly the promised size, also when another program changes the file meanwhile
                DWORD n2 = 0; if (!ReadFile(f.get(), b.data(), (DWORD)std::min<uint64_t>(left, b.size()), &n2, nullptr) || !n2) { bad(i.from, {GetLastError(), L"The file changed or became unreadable, so no archive was made"}); whole = false; break; }
                if (archive_write_data(a.get(), b.data(), n2) < 0) { bad(i.from, problem(a.get(), L"The archive could not be written")); whole = false; break; }
                left -= n2; p.bytes += n2; if (stop) whole = false;
            }
            if (!whole) break;
            ++p.files; ++r.files; r.bytes += i.size;
        }
        if (whole && archive_write_close(a.get()) != ARCHIVE_OK) { bad(file, problem(a.get(), L"The archive could not be finished")); whole = false; }
        if (!whole) archive_write_fail(a.get());
    }
    if (whole && !MoveFileExW(longPath(tmp).c_str(), longPath(file).c_str(), 0)) { bad(file, {GetLastError(), L"The archive could not be given its name"}); whole = false; }
    if (!whole) { DeleteFileW(longPath(tmp).c_str()); r.files = 0; r.bytes = 0; }
    r.cancelled = stop; return r;
}
}
