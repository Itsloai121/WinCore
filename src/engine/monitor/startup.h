// Programs that start with Windows. Switching one off goes through the journal, so it can always be switched on again.
#pragma once
#include "core/win.h"
namespace wc::monitor {
struct StartupPlaces { std::wstring runKey, approvedKey, folder, parked; bool machine = true; static StartupPlaces real(); };
struct StartupApp {
    std::wstring name, command, source; bool on = true, canChange = false; std::wstring why;   // why: what the state means when it cannot be changed here
    std::wstring key, value, file; int change = 0;                                             // change: its number in the journal when WinCore switched it off
};
std::vector<StartupApp> startupApps(const StartupPlaces& p = StartupPlaces::real());
Status switchStartup(const StartupApp& a, bool on, const StartupPlaces& p = StartupPlaces::real());
}
