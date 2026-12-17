// Screen space for the bar, asked for and given back through Windows' documented "application desktop toolbar" interface.
#pragma once
#include "layout.h"
namespace wc::bar {
inline constexpr UINT kBarMessage = WM_APP + 40;  // Windows tells the bar about changes with this message
bool reserve(HWND h);                             // false when Explorer is not running; try again after "TaskbarCreated"
RECT settle(HWND h, const RECT& monitor, Edge e, int thickness, bool reserved);   // where Windows lets the bar be
void release(HWND h);
void repair();                                    // makes Windows forget bars whose program is gone
struct Monitor { HMONITOR handle; RECT area; bool primary; };
std::vector<Monitor> monitors();                  // the main one first
}
