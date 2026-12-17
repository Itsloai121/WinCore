#include "copy.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "shell.h"
#include <algorithm>
#include <format>
#include <optional>
#include <thread>
namespace wc::files {
namespace {
constexpr uint64_t kBig = 32ull << 20;   // files from here on are copied one at a time; smaller ones side by side
struct Job { std::wstring from, to; uint64_t size; };
struct Folder { std::wstring from, to; DWORD attributes; FILETIME created, modified; };

class Copier {
    const CopyOptions& o_; CopyProgress& p_; const std::atomic<bool>& stop_; std::atomic<bool> halt_{false}; CopyResult r_;
    std::mutex m_, ask_, big_; std::optional<Conflict> always_; std::vector<Job> jobs_; std::vector<Folder> folders_;
    bool stopped() const { return stop_ || halt_; }
    void failed(const std::wstring& path, const Error& e) { std::scoped_lock l(m_); if (e.code == ERROR_ACCESS_DENIED || e.code == ERROR_ELEVATION_REQUIRED) r_.denied = true; r_.failed.push_back({path, e}); }
    void failed(const std::wstring& path, const wchar_t* what, DWORD code = 0) { failed(path, Error{code, what}); }

    // What to do about a name that is taken. Empty: nothing more to do for this file.
    std::optional<std::wstring> place(const std::wstring& from, const std::wstring& to, bool& replace) {
        replace = false;
        DWORD a = GetFileAttributesW(longPath(to).c_str());
        if (a == INVALID_FILE_ATTRIBUTES) return to;
        if (a & FILE_ATTRIBUTE_DIRECTORY) { failed(from, L"A folder with the same name is already there"); return {}; }
        std::scoped_lock l(ask_);
        if (stopped()) return {};
        bool all = false; Conflict c = always_ ? *always_ : o_.ask ? o_.ask(from, to, all) : Conflict::Skip;
        if (all) always_ = c;
        switch (c) {
            case Conflict::Stop: halt_ = true; return {};
            case Conflict::Skip: { std::scoped_lock k(m_); ++r_.skipped; return {}; }
            case Conflict::KeepBoth: return freeName(to);
            case Conflict::Replace: replace = true; if (a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(longPath(to).c_str(), a & ~FILE_ATTRIBUTE_READONLY); return to;
        }
        return {};
    }
    struct Track { Copier* c; uint64_t done = 0; };
    static DWORD CALLBACK tick(LARGE_INTEGER, LARGE_INTEGER at, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE, HANDLE, LPVOID d) {
        auto* t = static_cast<Track*>(d); uint64_t n = (uint64_t)at.QuadPart; if (n > t->done) { t->c->p_.bytes += n - t->done; t->done = n; }
        return t->c->stopped() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
    }
    void copyOne(const Job& j) {
        bool replace; auto to = place(j.from, j.to, replace);
        if (!to) { p_.bytes += j.size; ++p_.files; return; }
        p_.setCurrent(j.from);
        static std::atomic<uint32_t> n{0}; auto tmp = longPath(join(parentOf(*to), std::format(L".~wincore-{}-{}.part", GetCurrentProcessId(), ++n)));
        Track t{this}; DWORD flags = COPY_FILE_COPY_SYMLINK | COPY_FILE_FAIL_IF_EXISTS | (j.size > (4ull << 30) ? COPY_FILE_NO_BUFFERING : 0);   // very big files would push everything else out of the memory cache
        if (!CopyFileExW(longPath(j.from).c_str(), tmp.c_str(), tick, &t, nullptr, flags)) {
            DWORD e = GetLastError(); SetFileAttributesW(tmp.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(tmp.c_str());
            if (e == ERROR_REQUEST_ABORTED && stopped()) return;
            if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL) { halt_ = true; failed(j.from, L"The drive is full. Nothing more was copied", e); return; }
            if (e == ERROR_NOT_READY || e == ERROR_DEVICE_NOT_CONNECTED || e == ERROR_NO_SUCH_DEVICE || e == ERROR_DEV_NOT_EXIST) halt_ = true;
            failed(j.from, L"Could not be copied", e); p_.bytes += j.size > t.done ? j.size - t.done : 0; return;
        }
        if (!MoveFileExW(tmp.c_str(), longPath(*to).c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0)) {
            DWORD e = GetLastError(); SetFileAttributesW(tmp.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(tmp.c_str()); failed(j.from, L"The finished copy could not be given its name", e); return;
        }
        p_.bytes += j.size > t.done ? j.size - t.done : 0; ++p_.files;
        if (o_.move) {
            WIN32_FILE_ATTRIBUTE_DATA a{}, b{};
            bool same = GetFileAttributesExW(longPath(j.from).c_str(), GetFileExInfoStandard, &a) && GetFileAttributesExW(longPath(*to).c_str(), GetFileExInfoStandard, &b) && a.nFileSizeLow == b.nFileSizeLow && a.nFileSizeHigh == b.nFileSizeHigh;
            if (!same) { failed(j.from, L"The copy has another size, so the original was kept"); return; }
            if (a.dwFileAttributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(longPath(j.from).c_str(), a.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
            if (!DeleteFileW(longPath(j.from).c_str())) { failed(j.from, L"Copied, but the original could not be removed", GetLastError()); return; }
        }
        std::scoped_lock l(m_); ++r_.files; r_.bytes += j.size;
    }
    // Lists everything below a folder first, so the progress bar is honest and a full drive is noticed before starting.
    void collect(const std::wstring& from, const std::wstring& to) {
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (!GetFileAttributesExW(longPath(from).c_str(), GetFileExInfoStandard, &a)) { failed(from, L"Could not be read", GetLastError()); return; }
        if (!(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { uint64_t s = (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow; jobs_.push_back({from, to, s}); p_.totalBytes += s; ++p_.totalFiles; return; }
        folders_.push_back({from, to, a.dwFileAttributes, a.ftCreationTime, a.ftLastWriteTime});
        for (size_t i = folders_.size() - 1; i < folders_.size() && !stopped(); ++i) {
            auto f = folders_[i];
            DWORD e = listFolder(f.from, [&](const DirEntry& d) {
                auto x = join(f.from, d.name), y = join(f.to, d.name);
                if (d.folder() && d.link()) failed(x, L"This is a link to another folder and was not copied");
                else if (d.folder()) folders_.push_back({x, y, d.attributes, d.created, d.modified});
                else { jobs_.push_back({x, y, d.size}); p_.totalBytes += d.size; ++p_.totalFiles; }
                return !stopped();
            });
            if (e) failed(f.from, L"This folder could not be read", e);
        }
    }
    // Moving inside one drive only changes names. Returns false when it is another drive.
    bool rename(const std::wstring& from, const std::wstring& to) {
        DWORD a = GetFileAttributesW(longPath(from).c_str()), b = GetFileAttributesW(longPath(to).c_str());
        if (a == INVALID_FILE_ATTRIBUTES) { failed(from, L"Could not be read", GetLastError()); return true; }
        bool folder = a & FILE_ATTRIBUTE_DIRECTORY;
        if (folder && b != INVALID_FILE_ATTRIBUTES) {
            if (!(b & FILE_ATTRIBUTE_DIRECTORY)) { failed(from, L"A file with the same name is already there"); return true; }
            if (a & FILE_ATTRIBUTE_REPARSE_POINT) { failed(from, L"A folder with the same name is already there"); return true; }
            std::vector<std::wstring> names; listFolder(from, [&](const DirEntry& d) { names.emplace_back(d.name); return true; });
            for (auto& n : names) if (stopped() || !rename(join(from, n), join(to, n))) return stopped();
            RemoveDirectoryW(longPath(from).c_str());   // only works when it is empty, so anything skipped stays
            return true;
        }
        bool replace = false; std::wstring target = to;
        if (!folder) { auto t = place(from, to, replace); if (!t) return true; target = *t; }
        p_.setCurrent(from);
        if (MoveFileExW(longPath(from).c_str(), longPath(target).c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0)) { ++p_.files; std::scoped_lock l(m_); ++r_.files; return true; }
        DWORD e = GetLastError(); if (e == ERROR_NOT_SAME_DEVICE) return false;
        failed(from, L"Could not be moved", e); return true;
    }
    static bool sameDrive(const std::wstring& a, const std::wstring& b) {
        auto vol = [](const std::wstring& p) { wchar_t v[1024]{}; GetVolumePathNameW(parentOf(p).c_str(), v, 1024); return std::wstring(v); };
        return iequals(vol(a), vol(b));
    }
public:
    Copier(const CopyOptions& o, CopyProgress& p, const std::atomic<bool>& s) : o_(o), p_(p), stop_(s) {}
    CopyResult run(const std::vector<std::wstring>& from, const std::wstring& target) {
        auto into = fullPath(target);
        if (!isFolder(into)) { failed(into, L"The destination folder does not exist"); return std::move(r_); }
        for (auto& raw : from) {
            if (stopped()) break;
            auto f = fullPath(raw), to = join(into, nameOf(f));
            if (parentOf(f).empty()) { failed(f, L"A whole drive cannot be copied as one item"); continue; }
            if (o_.move) if (auto why = protectedReason(f); !why.empty()) { failed(f, why.c_str()); continue; }
            if (isFolder(f) && isInside(into, f)) { failed(f, L"A folder cannot be put inside itself"); continue; }
            if (iequals(parentOf(f), into)) { if (o_.move) { ++r_.skipped; continue; } to = freeName(to); }
            if (o_.move && !o_.neverRename && sameDrive(f, to) && rename(f, to)) continue;
            if (isFolder(f)) { DWORD a = GetFileAttributesW(longPath(f).c_str()); WIN32_FIND_DATAW d; FindHandle h(FindFirstFileW(longPath(f).c_str(), &d)); if ((a & FILE_ATTRIBUTE_REPARSE_POINT) && h && IsReparseTagNameSurrogate(d.dwReserved0)) { failed(f, L"This is a link to another folder and was not copied"); continue; } }
            collect(f, to);
        }
        p_.counting = false;
        ULARGE_INTEGER room{};
        if (!jobs_.empty() && !stopped() && GetDiskFreeSpaceExW(into.c_str(), &room, nullptr, nullptr) && p_.totalBytes > room.QuadPart) {
            failed(into, Error{ERROR_DISK_FULL, std::format(L"Not enough space: {} needed, {} free. Nothing was copied", formatBytes(p_.totalBytes), formatBytes(room.QuadPart))}); return std::move(r_);
        }
        std::vector<bool> made(folders_.size(), true);
        for (size_t i = 0; i < folders_.size() && !stopped(); ++i) if (!CreateDirectoryW(longPath(folders_[i].to).c_str(), nullptr)) {
            DWORD e = GetLastError(); made[i] = false;
            if (e != ERROR_ALREADY_EXISTS) failed(folders_[i].from, L"The folder could not be made", e);
            else if (!isFolder(folders_[i].to)) failed(folders_[i].from, L"A file with the same name is already there");
        }
        {
            std::atomic<size_t> next{0}; std::vector<std::jthread> t;
            int n = o_.threads > 0 ? o_.threads : std::clamp((int)std::thread::hardware_concurrency() / 2, 2, 8);
            for (int i = 0; i < std::min<int>(n, (int)jobs_.size()); ++i) t.emplace_back([&] {
                for (size_t k; !stopped() && (k = next++) < jobs_.size();) { if (jobs_[k].size >= kBig) { std::scoped_lock l(big_); if (!stopped()) copyOne(jobs_[k]); } else copyOne(jobs_[k]); } });
        }
        for (size_t i = folders_.size(); i-- > 0;) {   // dates last, because adding files changes them
            auto& f = folders_[i];
            if (made[i]) {
                Handle h(CreateFileW(longPath(f.to).c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
                if (h) SetFileTime(h.get(), &f.created, nullptr, &f.modified);
                DWORD a = f.attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_ARCHIVE); if (a & ~FILE_ATTRIBUTE_ARCHIVE) SetFileAttributesW(longPath(f.to).c_str(), a);
            }
            if (o_.move && !stopped()) { SetFileAttributesW(longPath(f.from).c_str(), f.attributes & ~FILE_ATTRIBUTE_READONLY); RemoveDirectoryW(longPath(f.from).c_str()); }   // only when empty
        }
        r_.cancelled = stop_ || (halt_ && r_.failed.empty());
        logInfo(L"{}: {} files, {}, {} skipped, {} failed{}", o_.move ? L"Move" : L"Copy", r_.files, formatBytes(r_.bytes), r_.skipped, r_.failed.size(), r_.cancelled ? L", cancelled" : L"");
        return std::move(r_);
    }
};
}
CopyResult copyItems(const std::vector<std::wstring>& from, const std::wstring& to, const CopyOptions& o, CopyProgress& p, const std::atomic<bool>& stop) { return Copier(o, p, stop).run(from, to); }
}
