// Paths, safe file writing and fast folder listing.
#pragma once
#include "win.h"
namespace wc {
std::wstring join(std::wstring_view dir, std::wstring_view name);
std::wstring parentOf(std::wstring_view path);      // "C:\a\b" -> "C:\a", "C:\a" -> "C:\", "C:\" -> ""
std::wstring nameOf(std::wstring_view path);
std::wstring extOf(std::wstring_view nameOrPath);   // lower case, without the dot
std::wstring longPath(std::wstring_view path);      // adds \\?\ so names over 260 characters and trailing dots work
std::wstring fullPath(const std::wstring& path);
bool isInside(std::wstring_view path, std::wstring_view folder);   // the folder itself counts
bool exists(const std::wstring& path);
bool isFolder(const std::wstring& path);
Status makeFolders(const std::wstring& path);
Status removeTree(const std::wstring& path);        // only for WinCore's own folders; links are removed, not followed
std::wstring knownFolder(const GUID& id);
std::wstring exePath();
std::wstring exeFolder();
std::wstring dataDir();                             // %LOCALAPPDATA%\WinCore, or WINCORE_DATA_DIR
std::wstring tempFolder(std::wstring_view prefix);  // a new empty folder

Result<std::string> readFile(const std::wstring& path, uint64_t maxBytes = 64ull << 20);
// The file is either the old one or the complete new one, also after a crash or power loss.
Status writeFileAtomic(const std::wstring& path, std::string_view data);
// The same for data in several pieces. durable false: does not wait for the disk; for files that can be rebuilt and are checked when read.
Status writeFileAtomic(const std::wstring& path, std::initializer_list<std::string_view> parts, bool durable);

struct DirEntry {
    std::wstring_view name;
    DWORD attributes = 0, reparseTag = 0;
    uint64_t size = 0, allocated = 0;
    FILETIME created{}, modified{};
    bool folder() const { return attributes & FILE_ATTRIBUTE_DIRECTORY; }
    bool hidden() const { return attributes & FILE_ATTRIBUTE_HIDDEN; }
    // Symbolic links, junctions and mount points. OneDrive folders are reparse points too, but not links.
    bool link() const { return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(reparseTag); }
    bool onlineOnly() const { return attributes & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE); }
};
// Calls fn for each entry except "." and "..". fn returns false to stop. Returns 0 or the Windows error.
DWORD listFolder(const std::wstring& path, const std::function<bool(const DirEntry&)>& fn);
}
