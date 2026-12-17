// The open windows a taskbar shows, and what clicking them does.
#pragma once
#include "core/win.h"
#include <unordered_map>
namespace wc::bar {
struct AppWindow { HWND hwnd = nullptr; std::wstring title, app; bool minimized = false; HMONITOR monitor = nullptr; };   // app: its name in the shell's Apps folder, or the path of its program
struct Group { std::wstring app; bool pinned = false; std::vector<AppWindow> windows; };
bool belongsOnTaskbar(HWND h);
class Tasks {
public:
    std::vector<AppWindow> windows();             // in the order they appeared, so buttons never jump around
private:
    struct Known { uint64_t order; std::wstring app; }; std::unordered_map<HWND, Known> known_; uint64_t next_ = 0;
};
std::vector<Group> group(const std::vector<std::wstring>& pinned, const std::vector<AppWindow>& windows, bool together);   // pinned first; together: one group per app
std::wstring appOf(HWND h);
std::wstring appName(const std::wstring& app);
Status launch(const std::wstring& app);
void bringUp(HWND h);
void minimize(HWND h);
void close(HWND h);
}
