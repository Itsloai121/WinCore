// Getting the plain Windows desktop back, and a report for finding out what went wrong.
#pragma once
#include "core/win.h"
namespace wc::hub {
struct Restored { std::vector<std::wstring> done, notes; };
// Closes the bar, ends Game Mode and puts back what both changed. Everything else of WinCore keeps working.
Restored restoreDesktop();
struct CompatCheck { std::wstring what, found; bool ok; };
std::vector<CompatCheck> compatibility();
// Plain text with versions, settings, changes to Windows and the last log lines. WinCore never sends it anywhere.
std::wstring report();
std::wstring withoutNames(std::wstring text);     // leaves out the names of the user, the computer and the user folder
}
