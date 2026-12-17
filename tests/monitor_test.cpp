#include "test.h"
#include "core/config.h"
#include "core/journal.h"
#include "core/system.h"
#include "engine/monitor/game.h"
#include "engine/monitor/monitor.h"
#include "engine/monitor/programs.h"
#include "engine/monitor/startup.h"
#include <algorithm>
#include <atomic>
#include <thread>
using namespace wc; using namespace wc::monitor;
TEST(monitor_numbers) {
    auto used = [] { FILETIME a, b, k, u; GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u); return ((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime); };
    Sampler s; s.totals(); s.processes(); auto c0 = used(); auto t0 = GetTickCount64(); std::atomic<bool> stop{false}; std::jthread busy([&] { while (!stop) YieldProcessor(); }); Sleep(600); auto t = s.totals(); auto v = s.processes(); double real = (used() - c0) / 100.0 / (double)(GetTickCount64() - t0) / GetActiveProcessorCount(ALL_PROCESSOR_GROUPS); stop = true;
    CHECK(t.cpu > 0 && t.cpu <= 100); CHECK(t.memoryTotal > 1ull << 30); CHECK(t.memoryUsed > 0 && t.memoryUsed < t.memoryTotal); CHECK(t.commitUsed <= t.commitLimit); CHECK(t.disk <= 100);
    CHECK(v.size() > 10); auto me = std::ranges::find(v, GetCurrentProcessId(), &Process::pid); REQUIRE(me != v.end()); CHECK(iequals(me->name, L"tests.exe")); CHECK(!me->user.empty()); CHECK(me->memory > 500000 && me->memory < 2ull << 30);
    CHECK(real > 0.1); CHECK(me->cpu > real * 0.7); CHECK(me->cpu < real * 1.4);   // compared with what Windows gave this program, so a busy computer does not matter
    CHECK(std::ranges::none_of(v, [](auto& p) { return p.pid == 0; })); CHECK(!processorName().empty());
}
TEST(monitor_chart_top) { CHECK_EQ(niceTop(0), 1.0); CHECK_EQ(niceTop(1), 1.0); CHECK_EQ(niceTop(1.2), 2.0); CHECK_EQ(niceTop(48), 50.0); CHECK_EQ(niceTop(51), 100.0); CHECK_EQ(niceTop(100), 100.0); CHECK_EQ(niceTop(-3), 1.0); }
static StartupPlaces places() { return {L"Software\\WinCoreTest\\Run", L"Software\\WinCoreTest\\Approved", join(test::folder(), L"Startup"), join(test::folder(), L"off"), false}; }
TEST(startup_switching) {
    auto p = places(); RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\WinCoreTest"); ScopeExit clean([] { RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\WinCoreTest"); });
    auto put = [&](const std::wstring& key, const wchar_t* n, DWORD type, const void* d, DWORD size) { RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), n, type, d, size); };
    put(p.runKey, L"App\x0645", REG_SZ, L"\"C:\\x y\\a.exe\" -q", 34); put(p.runKey, L"Off", REG_SZ, L"b.exe", 12); BYTE off[12]{3}; put(p.approvedKey + L"\\Run", L"Off", REG_BINARY, off, 12); BYTE odd[5]{3}; put(p.approvedKey + L"\\Run", L"App\x0645", REG_BINARY, odd, 5);   // unknown format: not believed
    CHECK_OK(writeFileAtomic(join(p.folder, L"Tool.lnk"), "x")); CHECK_OK(writeFileAtomic(join(p.folder, L"desktop.ini"), "x"));
    auto v = startupApps(p); REQUIRE(v.size() == 3); CHECK_EQ(v[0].name, L"App\x0645"); CHECK(v[0].on); CHECK_EQ(v[0].command, L"\"C:\\x y\\a.exe\" -q"); CHECK(!v[1].on); CHECK(!v[1].canChange); CHECK(!switchStartup(v[1], true, p)); CHECK_EQ(v[2].name, L"Tool");
    CHECK_OK(switchStartup(v[0], false, p)); CHECK_OK(switchStartup(v[2], false, p)); CHECK(!exists(join(p.folder, L"Tool.lnk"))); CHECK(!journal::readRegistry(HKEY_CURRENT_USER, p.runKey, L"App\x0645"));
    auto w = startupApps(p); REQUIRE(w.size() == 3); CHECK(!w[0].on); CHECK(w[0].canChange); CHECK_EQ(w[0].command, v[0].command); CHECK(!w[2].on); CHECK_EQ(w[2].name, L"Tool");
    CHECK_OK(switchStartup(w[0], true, p)); CHECK_OK(switchStartup(w[2], true, p)); auto z = startupApps(p); REQUIRE(z.size() == 3); CHECK(z[0].on); CHECK_EQ(z[0].command, v[0].command); CHECK(z[2].on); CHECK(exists(join(p.folder, L"Tool.lnk"))); CHECK(journal::pending().empty());
}
TEST(startup_list_of_this_computer) { for (auto& a : startupApps()) { CHECK(!a.name.empty()); CHECK(!a.command.empty()); } }
TEST(game_mode_is_undone) {
    auto exe = join(test::folder(), L"wincore-calm-test.exe"); CopyFileW(exePath().c_str(), exe.c_str(), FALSE); auto child = runProgram(exe, {L"--wait"}); REQUIRE(child); ScopeExit end([&] { TerminateProcess(child->get(), 0); WaitForSingleObject(child->get(), 3000); });
    CHECK_OK(Config::update([](Json& j) { j.setPath(L"game.powerPlan", false); Json a = Json::array(); a.push(L"WINCORE-calm-test.exe"); a.push(L"csrss.exe"); j.setPath(L"game.calmPrograms", a); }));
    CHECK(!game::active()); auto r = game::start(); CHECK(game::active()); CHECK_EQ(GetPriorityClass(child->get()), (DWORD)BELOW_NORMAL_PRIORITY_CLASS); CHECK_EQ(journal::pending(L"game").size(), 1u); CHECK_EQ(r.notes.size(), 0u); CHECK_EQ(GetPriorityClass(GetCurrentProcess()), (DWORD)NORMAL_PRIORITY_CLASS);
    CHECK(!game::endIfForgotten()); CHECK(game::active());                                                                                     // the computer was not restarted
    game::stop(); CHECK(!game::active()); CHECK_EQ(GetPriorityClass(child->get()), (DWORD)NORMAL_PRIORITY_CLASS); CHECK(journal::pending().empty());
    game::start(); CHECK_OK(writeFileAtomic(join(dataDir(), L"game.json"), "{\"boot\": 5}")); CHECK(game::endIfForgotten()); CHECK(!game::active()); CHECK_EQ(GetPriorityClass(child->get()), (DWORD)NORMAL_PRIORITY_CLASS);   // on since before a restart
    game::start(); TerminateProcess(child->get(), 0); WaitForSingleObject(child->get(), 3000); game::stop(); CHECK(journal::pending().empty()); CHECK(!game::active());       // the program ended in the meantime
}
