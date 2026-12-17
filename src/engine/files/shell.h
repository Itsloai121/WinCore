// File actions done by Windows itself: Recycle Bin, rename, copying into protected places. Windows shows its own questions
// and asks for administrator rights when a place needs them.
#pragma once
#include "core/win.h"
namespace wc::files {
// Why WinCore refuses to delete, move or rename this; empty when it is fine. Covers drives, Windows, Program Files and the
// user folders themselves. Only looks at the path, never touches the item.
std::wstring protectedReason(const std::wstring& path);
Status mayRemove(const std::vector<std::wstring>& paths);   // all of them must be fine
struct Recycled { std::vector<std::wstring> done; bool cancelled = false; };
// Moves items to the Recycle Bin, after mayRemove() agreed. Windows asks before anything would be deleted for good.
// Needs COM on the calling thread.
Result<Recycled> recycle(HWND owner, const std::vector<std::wstring>& paths);
Result<std::wstring> newFolder(HWND owner, const std::wstring& parent);   // returns the new path
Status rename(HWND owner, const std::wstring& path, const std::wstring& newName);
Status copyWithWindows(HWND owner, const std::vector<std::wstring>& from, const std::wstring& to, bool move);   // for protected places
std::wstring badName(const std::wstring& name);          // why this cannot be a file name, or empty
std::wstring freeName(const std::wstring& path);         // "report (2).pdf" when the name is taken
}
