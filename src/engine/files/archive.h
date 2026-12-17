// ZIP and 7z through libarchive. Archives are treated as hostile: no entry can land outside the chosen folder.
#pragma once
#include "copy.h"
#include <optional>
namespace wc::files {
struct ArchiveItem { std::wstring path; uint64_t size = 0; FILETIME modified{}; bool folder = false; };   // path with backslashes
bool isArchive(std::wstring_view path);                                   // .zip or .7z
Result<std::vector<ArchiveItem>> listArchive(const std::wstring& file, const std::atomic<bool>& stop);
struct ExtractOptions { std::vector<std::wstring> only; std::function<Conflict(const std::wstring&, const std::wstring&, bool&)> ask; uint64_t keepFree = 200ull << 20; };
// only: these paths and everything below them; empty means all. Files keep the "came from the internet" mark of the archive.
CopyResult extractArchive(const std::wstring& file, const std::wstring& toFolder, const ExtractOptions& o, CopyProgress& p, const std::atomic<bool>& stop);
// The ending of `file` chooses ZIP or 7z. The archive appears under its name only when complete.
CopyResult createArchive(const std::wstring& file, const std::vector<std::wstring>& items, CopyProgress& p, const std::atomic<bool>& stop);
// The path an entry may be written to below the target folder, or empty when the name is absolute, climbs up with "..",
// names a stream or a device, or is otherwise not a plain relative path.
std::optional<std::wstring> safeEntryPath(std::wstring_view entry);
}
