#include "test.h"
#include "core/config.h"
#include "engine/bar/layout.h"
#include "engine/bar/screen.h"
#include "engine/bar/status.h"
#include "engine/bar/tasks.h"
#include "engine/bar/theme.h"
#include <algorithm>
using namespace wc; using namespace wc::bar;
TEST(theme_files) {
    auto all = themes(); REQUIRE(all.size() == 5); for (auto& t : all) { auto b = fromJson(toJson(t)); REQUIRE(b); b->builtIn = true; CHECK(*b == t); }
    Theme t = all[0]; t.name = L"\x0623\x0632\x0631\x0642 blue"; t.top = 0x0000FF; t.builtIn = false; CHECK_OK(saveTheme(t)); all = themes(); REQUIRE(all.size() == 6); CHECK(all[5] == t);
    CHECK(!saveTheme(themes()[1])); t.name = L"midnight"; CHECK(!saveTheme(t)); t.name = L"..\\evil"; CHECK(!saveTheme(t)); t.name = L""; CHECK(!saveTheme(t));
    auto f = join(test::folder(), L"x.json"); CHECK_OK(exportTheme(all[5], f)); CHECK_OK(removeTheme(all[5].name)); CHECK_EQ(themes().size(), 5u); auto in = importTheme(f); REQUIRE(in); CHECK_EQ(themes().size(), 6u); CHECK_OK(removeTheme(in->name)); CHECK(!removeTheme(L"Light")); CHECK(!removeTheme(L"..\\settings"));
    auto bad = [&](const char* s) { (void)writeFileAtomic(f, s); return !importTheme(f); };
    CHECK(bad("{}")); CHECK(bad("not json")); CHECK(bad("{\"wincoreTheme\":1,\"name\":\"x\",\"colors\":{\"top\":\"red\"}}")); CHECK(bad("{\"wincoreTheme\":1,\"name\":\"x\",\"opacity\":5}")); CHECK(bad("{\"wincoreTheme\":1,\"name\":\"x\",\"shape\":\"star\"}")); CHECK(bad("{\"wincoreTheme\":1,\"name\":\"a/b\"}")); CHECK(!bad("{\"wincoreTheme\":1,\"name\":\"plain\"}"));
    CHECK_OK(applyTheme(themes()[3])); auto c = Config::load(); CHECK_EQ(currentTheme(c).name, L"Windows 98 style"); CHECK(c.on(L"bar.labels")); CHECK_EQ(c.num(L"bar.size"), 32);
    CHECK_OK(applyTheme(themes().back())); CHECK_OK(removeTheme(L"plain")); CHECK_EQ(currentTheme(Config::load()).name, L"Midnight");   // the chosen theme is gone
    CHECK_OK(Config::reset());
}
static bool apart(const Places& p, float length, bool vertical) {
    std::vector<Box> v = p.buttons; v.insert(v.end(), p.tasks.begin(), p.tasks.end()); if (!p.more.empty()) v.push_back(p.more); for (auto& w : p.widgets) if (!w.empty()) v.push_back(w);
    float end = 0; for (auto& b : v) { float at = vertical ? b.y : b.x, size = vertical ? b.h : b.w; if (at < end - .01f || at + size > length + .01f) return false; end = at + size; } return true;
}
TEST(bar_layout) {
    for (bool vertical : {false, true}) for (bool centered : {false, true}) for (int tasks : {0, 1, 8, 60}) for (float length : {160.f, 400.f, 1536.f}) {
        Wants w; (vertical ? w.height : w.width) = length; (vertical ? w.width : w.height) = 44; w.vertical = vertical; w.centered = centered; w.buttons = {44, 44, 44}; w.widgets = {50, 50, 60, 60, 80}; w.tasks = tasks; w.taskMin = 44; w.taskMax = 180;
        auto p = arrange(w); CHECK(apart(p, length, vertical) || length < 200); CHECK_EQ((int)p.tasks.size() + p.hidden, tasks); CHECK_EQ(p.hidden > 0, !p.more.empty());
    }
    Wants w; w.width = 1000; w.height = 44; w.buttons = {44}; w.widgets = {50, 80}; w.tasks = 3; w.taskMin = 44; w.taskMax = 44; auto p = arrange(w); CHECK_EQ(p.buttons[0].x, 6.f); CHECK(p.widgets[1].x + p.widgets[1].w <= 1000.f - 6); CHECK_EQ(p.hidden, 0);
    w.centered = true; p = arrange(w); CHECK(p.buttons[0].x > 400 && p.buttons[0].x < 420); w.width = 180; w.centered = false; p = arrange(w); CHECK(p.widgets[0].empty()); CHECK(!p.widgets[1].empty());   // the clock stays longest
    RECT m{-1920, 0, 0, 1080}; auto r = stripAt(m, Edge::Right, 50); CHECK_EQ((int)r.left, -50); CHECK_EQ((int)r.bottom, 1080); r = stripAt(m, Edge::Bottom, 40); CHECK_EQ((int)r.top, 1040); CHECK(edgeOf(L"left") == Edge::Left); CHECK(edgeOf(L"?") == Edge::Top); CHECK(!monitors().empty()); CHECK(monitors()[0].primary);
}
TEST(bar_groups) {
    auto w = [](int n, const wchar_t* app) { AppWindow a; a.hwnd = (HWND)(INT_PTR)n; a.app = app; return a; }; std::vector<AppWindow> all{w(1, L"a"), w(2, L"b"), w(3, L"A"), w(4, L""), w(5, L"")};
    auto g = group({L"b", L"c", L"B"}, all, true); REQUIRE(g.size() == 5); CHECK(g[0].pinned); CHECK_EQ(g[0].windows.size(), 1u); CHECK_EQ(g[1].app, L"c"); CHECK(g[1].windows.empty()); CHECK_EQ(g[2].windows.size(), 2u); CHECK_EQ(g[3].windows.size(), 1u);   // unknown programs stay apart
    g = group({L"b"}, all, false); REQUIRE(g.size() == 5); CHECK_EQ(g[1].windows[0].hwnd, (HWND)1); CHECK_EQ(g[2].windows[0].hwnd, (HWND)3);
}
TEST(bar_windows_and_status) {
    HWND h = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_APPWINDOW, L"STATIC", L"bar \x0645 test", WS_POPUP, -3000, -3000, 10, 10, nullptr, nullptr, nullptr, nullptr); REQUIRE(h); Tasks t; auto has = [&] { auto v = t.windows(); return std::ranges::find(v, h, &AppWindow::hwnd) != v.end(); };
    CHECK(!has()); ShowWindow(h, SW_SHOWNOACTIVATE); CHECK(has()); for (auto& x : t.windows()) if (x.hwnd == h) { CHECK_EQ(x.title, L"bar \x0645 test"); CHECK(iequals(nameOf(x.app), L"tests.exe")); CHECK(!appName(x.app).empty()); }
    SetWindowLongPtrW(h, GWL_EXSTYLE, WS_EX_TOOLWINDOW); CHECK(!has()); DestroyWindow(h); CHECK(!has());
    int calls = 0; Volume v([&] { ++calls; }); CHECK(v.percent() >= 0 && v.percent() <= 100); auto b = battery(); CHECK(!b.present || (b.percent >= 0 && b.percent <= 100)); CHECK(!clockText(false).empty()); CHECK(clockText(true).size() > clockText(false).size()); CHECK(dateText(true).size() > dateText(false).size() || !dateText(true).empty());
}
