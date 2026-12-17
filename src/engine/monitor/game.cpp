#include "game.h"
#include "core/fs.h"
#include "core/journal.h"
#include "core/log.h"
#include "core/text.h"
#include "programs.h"
#include <powrprof.h>
#include <algorithm>
#include <format>
namespace wc::game {
static std::wstring stateFile() { return join(dataDir(), L"game.json"); }
static int64_t bootMinute() { FILETIME f; GetSystemTimeAsFileTime(&f); return ((int64_t)((uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime) / 10000 - (int64_t)GetTickCount64()) / 60000; }
bool active() { return Config::load().on(L"game.active"); }
std::optional<GUID> fastPowerPlan() {
    for (ULONG i = 0;; ++i) { GUID g; DWORD n = sizeof g; if (PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, i, reinterpret_cast<UCHAR*>(&g), &n)) return {}; if (g == GUID_MIN_POWER_SAVINGS) return g; }
}
Report start() {
    Report r; auto c = Config::load(); auto take = [&](Status s, std::wstring ok) { if (s) r.done.push_back(std::move(ok)); else r.notes.push_back(s.error().text()); };
    Json j = Json::object(); j.set(L"boot", (double)bootMinute());
    if (auto w = writeFileAtomic(stateFile(), j.dump()); !w) { r.notes.push_back(w.error().text()); return r; }
    if (c.on(L"game.powerPlan")) { if (auto p = fastPowerPlan()) take(journal::setPowerPlan(L"game", *p), L"Power plan: High performance"); else r.notes.push_back(L"This computer does not offer the High performance power plan"); }
    auto names = c.list(L"game.calmPrograms");
    if (!names.empty()) for (auto& p : programs::running()) {
        if (std::ranges::none_of(names, [&](auto& n) { return iequals(n, p.name); }) || !programs::canEnd(p.pid)) continue;   // the same programs we would not end, we do not slow down either
        Handle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid)); if (!h || GetPriorityClass(h.get()) != NORMAL_PRIORITY_CLASS) continue;
        take(journal::setPriority(L"game", p.pid, BELOW_NORMAL_PRIORITY_CLASS), std::format(L"Lower priority: {}", p.name));
    }
    if (c.on(L"game.pauseIndexing")) r.done.push_back(L"File indexing is paused"); if (c.on(L"game.keepAwake")) r.done.push_back(L"The screen stays on");
    if (auto s = Config::set(L"game.active", true); !s) { r.notes.push_back(s.error().text()); journal::undo(L"game"); r.done.clear(); }
    logInfo(L"Game Mode on: {} changes, {} notes", r.done.size(), r.notes.size()); return r;
}
Report stop() {
    Report r; auto u = journal::undo(L"game"); if (u.restored) r.done.push_back(std::format(L"{} {} put back", u.restored, u.restored == 1 ? L"setting" : L"settings")); r.notes = u.notes;
    if (auto s = Config::set(L"game.active", false); !s) r.notes.push_back(s.error().text());
    DeleteFileW(stateFile().c_str()); logInfo(L"Game Mode off"); return r;
}
bool endIfForgotten() {
    if (!active()) return false;
    auto t = readFile(stateFile()); auto j = t ? Json::parse(*t) : Result<Json>(Json()); if (j && std::abs(j->operator[](L"boot").number() - (double)bootMinute()) <= 3) return false;   // still the same session; the clock may have been set a little
    logInfo(L"Game Mode was still on from before the restart"); stop(); return true;
}
void keepAwake(bool on) { SetThreadExecutionState(on ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED : ES_CONTINUOUS); }
}
