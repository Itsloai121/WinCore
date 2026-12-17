// Copies and moves files on several threads. A copy gets its real name only when it is complete, so a full drive, a pulled
// USB stick or Cancel never leaves a broken file that looks fine. When moving, the original goes away only after that.
#pragma once
#include "core/win.h"
#include <atomic>
#include <mutex>
namespace wc::files {
enum class Conflict { Skip, Replace, KeepBoth, Stop };
struct Failure { std::wstring path; Error error; };
struct CopyProgress {
    std::atomic<uint64_t> bytes{0}, totalBytes{0}, files{0}, totalFiles{0}; std::atomic<bool> counting{true};
    void setCurrent(const std::wstring& s) { std::scoped_lock l(m_); current_ = s; }
    std::wstring current() const { std::scoped_lock l(m_); return current_; }
private: mutable std::mutex m_; std::wstring current_;
};
struct CopyOptions {
    bool move = false; int threads = 0;          // 0: chosen from the number of processors
    bool neverRename = false;                    // move by copying and deleting even inside one drive; tests use this
    // Called from worker threads, one at a time, when a file with that name is already there. Set forAll to not be asked again.
    std::function<Conflict(const std::wstring& from, const std::wstring& to, bool& forAll)> ask;
};
struct CopyResult { uint64_t files = 0, skipped = 0, bytes = 0; bool cancelled = false, denied = false; std::vector<Failure> failed; bool ok() const { return !cancelled && failed.empty(); } };
// Links to folders are never followed; they are reported. Copying into the same folder makes "name (2)".
CopyResult copyItems(const std::vector<std::wstring>& from, const std::wstring& toFolder, const CopyOptions& o, CopyProgress& p, const std::atomic<bool>& stop);
}
