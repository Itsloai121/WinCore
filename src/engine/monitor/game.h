// Game Mode: a few settings that are changed while you play and put back afterwards. It never touches anything that
// protects Windows, and every change is written down first, so it is undone even after a crash or a restart.
#pragma once
#include "core/config.h"
#include <optional>
namespace wc::game {
struct Report { std::vector<std::wstring> done, notes; };
Report start();                                  // does what the settings under "game" say
Report stop();
bool active();
bool endIfForgotten();                           // call at start-up: stops a Game Mode that was still on when the computer was restarted
std::optional<GUID> fastPowerPlan();             // "High performance", when this computer offers it
void keepAwake(bool on);                         // while the calling program runs
}
