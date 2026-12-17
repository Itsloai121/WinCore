// Monitor: live processor, memory, disk and network charts, running programs, startup programs and Game Mode.
//   wincore-monitor [--tab 0..3] [--pin]
// Measuring runs on its own thread and stops while the window is minimised.
#include "core/fs.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/monitor/game.h"
#include "engine/monitor/monitor.h"
#include "engine/monitor/programs.h"
#include "engine/monitor/startup.h"
#include "ui/icons.h"
#include <shlobj.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <set>
#include <thread>
using namespace wc;
using monitor::Process;
using ui::Rect;

class MonitorWindow : public ui::Window {
    enum Id { TabLive = 1, TabPrograms, TabStartup, TabGame, Filter, End, Programs, Startup, Switch, WindowsPage, Plan, Awake, Pause, Calm, AddCalm, RemoveCalm, Play };
    static constexpr size_t kPoints = 61; static constexpr float kTop = 52, kFoot = 30;
    struct Chart { const wchar_t* name; std::wstring now, more; std::vector<double> a, b; double top; std::function<std::wstring(double)> show; const wchar_t *an = nullptr, *bn = nullptr; };
    int tab_; bool pin_; std::deque<monitor::Totals> past_; std::vector<Process> all_; std::vector<size_t> rows_; std::vector<monitor::StartupApp> startup_; std::vector<std::wstring> calm_; std::vector<std::wstring> said_;
    int sort_ = 1; bool desc_ = true, switching_ = false; POINT mouse_{-1, -1}; bool tracking_ = false; std::wstring cpuName_ = monitor::processorName(), filter_; int interval_ = 1000;
    HWND tabs_[4]{}, find_{}, end_{}, list_{}, startList_{}, switch_{}, page_{}, plan_{}, awake_{}, pause_{}, calmList_{}, add_{}, remove_{}, play_{}; std::unique_ptr<ui::Icons> icons_;
    std::mutex m_; std::condition_variable cv_; bool quit_ = false, asleep_ = false; std::jthread worker_;
public:
    MonitorWindow(int tab, bool pin) : tab_(tab), pin_(pin) {}
    ~MonitorWindow() override { { std::scoped_lock l(m_); quit_ = true; } cv_.notify_all(); if (worker_.joinable()) worker_.join(); }
    bool open() {
        if (!create(L"Monitor", WS_OVERLAPPEDWINDOW, 0, 980, 680)) return false;
        icons_ = std::make_unique<ui::Icons>(dispatcher(), [this] { InvalidateRect(list_, nullptr, FALSE); });
        static const struct { const wchar_t* first; wchar_t second; } names[] = {{L"Live", 0xE9D9}, {L"Programs", 0xE71D}, {L"Startup", 0xE7E8}, {L"Game Mode", 0xE7FC}};
        for (int i = 0; i < 4; ++i) tabs_[i] = button(TabLive + i, names[i].first, ui::Button::Tab, names[i].second);
        find_ = edit(Filter, L"Filter by name"); end_ = button(End, L"End program", ui::Button::Danger);
        list_ = list(Programs, LVS_SINGLESEL | LVS_SHAREIMAGELISTS, {{L"Program", 300.f}, {L"Processor", -90.f}, {L"Memory", -100.f}, {L"Disk", -100.f}, {L"User", 120.f}, {L"Number", -70.f}}); ListView_SetImageList(list_, ui::Icons::systemImages(false), LVSIL_SMALL);
        startList_ = list(Startup, LVS_SINGLESEL, {{L"Program", 220.f}, {L"State", 190.f}, {L"Where", 110.f}, {L"Command", 300.f}});
        switch_ = button(Switch, L"Switch off"); page_ = button(WindowsPage, L"Windows' startup settings", ui::Button::Normal, 0xE8A7);
        plan_ = button(Plan, L"Use the High performance power plan", ui::Button::Toggle); awake_ = button(Awake, L"Keep the screen on", ui::Button::Toggle); pause_ = button(Pause, L"Pause WinCore's file indexing", ui::Button::Toggle);
        calmList_ = list(Calm, LVS_SINGLESEL | LVS_NOCOLUMNHEADER, {{L"Programs", 300.f}}); add_ = button(AddCalm, L"Add…"); remove_ = button(RemoveCalm, L"Remove"); play_ = button(Play, L"Start Game Mode", ui::Button::Accent);
        if (game::endIfForgotten()) said_ = {L"Game Mode was still on from before the last restart. Everything was put back."};
        settingsChanged(); applyLook(); choose(tab_); appear(pin_); worker_ = std::jthread([this] { measure(); });
        return true;
    }
private:
    void measure() {
        monitor::Sampler s; s.totals();
        for (;;) {
            bool programs; int wait;
            { std::unique_lock l(m_); wait = interval_; cv_.wait_for(l, std::chrono::milliseconds(past_.empty() ? 250 : wait), [&] { return quit_; }); cv_.wait(l, [&] { return quit_ || !asleep_; }); if (quit_) return; programs = tab_ == 1; }
            auto t = s.totals(); std::vector<Process> v; if (programs) v = s.processes();
            dispatcher()->post([this, t, programs, v = std::move(v)]() mutable { take(t, programs, std::move(v)); });
        }
    }
    void take(const monitor::Totals& t, bool programs, std::vector<Process> v) {
        { std::scoped_lock l(m_); past_.push_back(t); if (past_.size() > kPoints) past_.pop_front(); }
        if (programs && tab_ == 1) arrange(&v);
        if (tab_ < 2) repaint();
    }
    void choose(int t) {
        { std::scoped_lock l(m_); tab_ = t; } for (int i = 0; i < 4; ++i) check(tabs_[i], i == t);
        for (HWND h : {find_, end_, list_}) show(h, t == 1); for (HWND h : {startList_, switch_, page_}) show(h, t == 2); for (HWND h : {plan_, awake_, pause_, calmList_, add_, remove_, play_}) show(h, t == 3);
        if (t == 2) loadStartup(); layout(); repaint();
    }

    // ------------------------------------------------------------ programs
    void arrange(std::vector<Process>* fresh = nullptr) {
        DWORD keep = 0; std::wstring name; if (auto s = chosen()) { keep = s->pid; name = s->name; }   // before the new list comes in: the rows still belong to the old one
        if (fresh) all_ = std::move(*fresh);
        rows_.clear(); auto f = lower(filter_); for (size_t i = 0; i < all_.size(); ++i) if (f.empty() || lower(all_[i].name).find(f) != std::wstring::npos) rows_.push_back(i);
        std::ranges::stable_sort(rows_, [&](size_t x, size_t y) {
            auto &a = all_[x], &b = all_[y]; int c = 0; auto cmp = [](auto p, auto q) { return p < q ? -1 : p > q ? 1 : 0; };
            switch (sort_) { case 0: c = lower(a.name).compare(lower(b.name)); break; case 1: c = cmp(std::round(a.cpu * 10), std::round(b.cpu * 10)); break; case 2: c = cmp(a.memory, b.memory); break; case 3: c = cmp(a.disk, b.disk); break; case 4: c = lower(a.user).compare(lower(b.user)); break; case 5: c = cmp(a.pid, b.pid); break; }
            if (!c) { c = cmp(b.memory, a.memory); return c < 0; } return desc_ ? c > 0 : c < 0; });
        switching_ = true; ui::setRows(list_, (int)rows_.size()); ListView_SetItemState(list_, -1, 0, LVIS_SELECTED); for (size_t i = 0; keep && i < rows_.size(); ++i) if (all_[rows_[i]].pid == keep && all_[rows_[i]].name == name) ListView_SetItemState(list_, (int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); switching_ = false;
        ui::sortArrow(list_, sort_, desc_); EnableWindow(end_, chosen() != nullptr);
    }
    const Process* chosen() const { auto s = ui::selectedRows(list_); return s.empty() || (size_t)s[0] >= rows_.size() ? nullptr : &all_[rows_[(size_t)s[0]]]; }
    void end() {
        auto* s = chosen(); if (!s) return; auto p = *s; auto when = programs::startedAt(p.pid);
        if (auto ok = programs::canEnd(p.pid); !ok) { ui::tell(h_, L"\"" + p.name + L"\" cannot be ended", ok.error().text()); return; }
        if (ui::question(h_, L"End \"" + p.name + L"\"?", L"Work that is not saved in this program will be lost.", L"End program", {}, true) != ui::Answer::First) return;
        if (when != programs::startedAt(p.pid)) return;   // it ended while the question was open, and the number may belong to another program now
        auto r = programs::end(p.pid);
        if (!r && r.error().code == ERROR_ACCESS_DENIED) { if (ui::question(h_, L"This program runs as administrator", L"Windows will ask for your permission to end it.", L"Ask Windows") != ui::Answer::First) return; r = programs::endAsAdministrator(h_, p.pid); }
        if (!r && r.error().code != ERROR_CANCELLED) ui::tell(h_, L"The program is still running", r.error().text(), true);
    }

    // ------------------------------------------------------------ startup
    void loadStartup() { startup_ = monitor::startupApps(); ui::setRows(startList_, (int)startup_.size()); startupButtons(); }
    monitor::StartupApp* startupChosen() { auto s = ui::selectedRows(startList_); return s.empty() || (size_t)s[0] >= startup_.size() ? nullptr : &startup_[(size_t)s[0]]; }
    void startupButtons() { auto* a = startupChosen(); EnableWindow(switch_, a && a->canChange); ui::setText(switch_, a && !a->on ? L"Switch on" : L"Switch off"); }
    void switchStartup() { if (auto* a = startupChosen()) { auto name = a->name; if (auto r = monitor::switchStartup(*a, !a->on); !r) ui::tell(h_, L"Nothing was changed", r.error().text(), true); loadStartup(); for (size_t i = 0; i < startup_.size(); ++i) if (startup_[i].name == name) ui::selectRow(startList_, (int)i); startupButtons(); } }

    // ------------------------------------------------------------ Game Mode
    void settingsChanged() override {
        auto c = Config::load(); { std::scoped_lock l(m_); interval_ = c.num(L"monitor.intervalMs"); } bool on = c.on(L"game.active"); static const bool offered = game::fastPowerPlan().has_value();
        check(plan_, c.on(L"game.powerPlan") && offered); check(awake_, c.on(L"game.keepAwake")); check(pause_, c.on(L"game.pauseIndexing")); calm_ = c.list(L"game.calmPrograms"); ui::setRows(calmList_, (int)calm_.size());
        for (HWND h : {awake_, pause_, add_, remove_}) EnableWindow(h, !on); EnableWindow(plan_, !on && offered); ui::setText(play_, on ? L"Stop Game Mode" : L"Start Game Mode"); game::keepAwake(on && c.on(L"game.keepAwake")); repaint();
    }
    void set(const wchar_t* key, Json v) { if (auto r = Config::set(key, std::move(v)); !r) ui::tell(h_, L"This setting was not saved", r.error().text(), true); }
    void saveCalm() { Json a = Json::array(); for (auto& n : calm_) a.push(n); set(L"game.calmPrograms", std::move(a)); }
    void addCalm() {
        std::set<std::wstring> names; for (auto& p : programs::running()) if (p.memory > 20 << 20 && !isInside(p.path, knownFolder(FOLDERID_Windows)) && programs::canEnd(p.pid) && std::ranges::none_of(calm_, [&](auto& n) { return iequals(n, p.name); })) names.insert(lower(p.name));
        if (names.empty()) { ui::tell(h_, L"No other programs are running", L"Start the program you want to calm down, then add it here."); return; }
        std::vector<std::pair<int, std::wstring>> items; std::vector<std::wstring> list(names.begin(), names.end()); for (size_t i = 0; i < list.size() && i < 40; ++i) items.push_back({(int)i + 1, list[i]});
        RECT r; GetWindowRect(add_, &r); if (int k = ui::menu(h_, {r.left, r.bottom}, items)) { calm_.push_back(list[(size_t)k - 1]); saveCalm(); }
    }
    void play() {
        auto r = game::active() ? game::stop() : game::start(); said_ = r.done; for (auto& n : r.notes) said_.push_back(L"Note: " + n); if (said_.empty()) said_.push_back(L"Nothing needed changing."); settingsChanged();
    }

    // ------------------------------------------------------------ look
    void layout() override {
        if (!play_) return;
        auto c = client(); float x = 12; for (int i = 0; i < 4; ++i) { float w = i == 3 ? 128.f : 108.f; place(tabs_[i], {x, 10, w, 32}); x += w + 6; }
        place(find_, {22, kTop + 14, 240, 20}); place(end_, {c.w - 136, kTop + 9, 124, 30}); place(list_, {12, kTop + 48, c.w - 24, c.h - kTop - 48 - kFoot}); stretchColumn(list_, 0, 200);
        place(page_, {12, c.h - 46, 220, 34}); place(switch_, {c.w - 136, c.h - 46, 124, 34}); place(startList_, {12, kTop + 44, c.w - 24, c.h - kTop - 44 - 58}); stretchColumn(startList_, 3, 200);
        float y = kTop + 84; for (HWND h : {plan_, awake_, pause_}) { place(h, {24, y, 340, 30}); y += 36; }
        place(calmList_, {24, y + 48, 340, std::max(60.f, c.h - y - 48 - 64)}); stretchColumn(calmList_, 0, 100); place(add_, {24, c.h - 52, 100, 32}); place(remove_, {130, c.h - 52, 100, 32}); place(play_, {c.w - 224, c.h - 60, 200, 42});
    }
    std::vector<Chart> charts() const {
        std::vector<Chart> v; auto t = past_.empty() ? monitor::Totals{} : past_.back(); auto percent = [](double x) { return std::format(L"{:.0f}%", x); }; auto speed = [](double x) { return monitor::formatSpeed((uint64_t)x); };
        Chart cpu{L"Processor", percent(t.cpu), cpuName_, {}, {}, 100, percent}, mem{L"Memory", percent(t.memoryTotal ? 100.0 * (double)t.memoryUsed / (double)t.memoryTotal : 0), std::format(L"{} of {} in use", formatBytes(t.memoryUsed), formatBytes(t.memoryTotal)), {}, {}, 100, percent};
        Chart disk{L"Disk", t.disk < 0 ? L"—" : percent(t.disk), t.disk < 0 ? L"Windows gives no numbers for this" : std::format(L"reading {},  writing {}", speed((double)t.diskRead), speed((double)t.diskWrite)), {}, {}, 100, percent}, net{L"Network", speed((double)(t.netDown + t.netUp)), {}, {}, {}, 1, speed, L"Download", L"Upload"};
        double most = 10240; for (auto& p : past_) { cpu.a.push_back(p.cpu); mem.a.push_back(p.memoryTotal ? 100.0 * (double)p.memoryUsed / (double)p.memoryTotal : 0); disk.a.push_back(std::max(0.0, p.disk)); net.a.push_back((double)p.netDown); net.b.push_back((double)p.netUp); most = std::max({most, (double)p.netDown, (double)p.netUp}); }
        net.top = monitor::niceTop(most / 1024) * 1024; if (most > 500 * 1024) net.top = monitor::niceTop(most / 1048576) * 1048576;   // round in the unit that is shown
        v.push_back(std::move(cpu)); v.push_back(std::move(mem)); v.push_back(std::move(disk)); v.push_back(std::move(net)); return v;
    }
    void chart(ui::Canvas& c, const Chart& k, const Rect& r) const {
        auto& p = colors(); ui::Color one = ui::rgb(p.dark ? 0x338CED : 0x257DE0), two = ui::rgb(p.dark ? 0xE76624 : 0xF47230); if (p.contrast) { one = p.accent; two = p.text; }
        c.fill(r, p.panel, 8); ui::Font name; name.size = 13; name.weight = 600; ui::Font big; big.size = 24; big.weight = 600; big.align = ui::Align::Right; ui::Font tiny; tiny.size = 11.5f;
        c.text(k.name, {r.x + 14, r.y + 10, r.w / 2, 20}, name, p.text); c.text(k.now, {r.x + r.w / 2, r.y + 8, r.w / 2 - 14, 30}, big, p.text);
        if (k.an) { float x = r.x + 14, y = r.y + 41; for (auto [label, col, v] : {std::tuple{k.an, one, &k.a}, {k.bn, two, &k.b}}) { c.fill({x, y - 2, 12, 3}, col, 1.5f); auto n = std::format(L"{}  {}", label, k.show(v->empty() ? 0 : v->back())); float w = c.measure(n, tiny); c.text(n, {x + 17, y - 9, w + 4, 16}, tiny, p.dim); x += w + 34; } }
        else c.text(k.more, {r.x + 14, r.y + 32, r.w - 28, 16}, tiny, p.dim);
        Rect q{r.x + 14, r.y + 58, r.w - 28 - 62, r.h - 58 - 28}; if (q.h < 30 || q.w < 60) return;
        for (int i = 0; i <= 2; ++i) { float y = q.y + q.h * (float)i / 2; c.line(q.x, y, q.right(), y, p.border); c.text(k.show(k.top * (2 - i) / 2), {q.right() + 6, y - 9, 60, 18}, tiny, p.dim); }
        c.text(std::format(L"{} s ago", (kPoints - 1) * (size_t)interval_ / 1000), {q.x, q.bottom() + 6, 100, 16}, tiny, p.dim); ui::Font right = tiny; right.align = ui::Align::Right; c.text(L"now", {q.right() - 60, q.bottom() + 6, 60, 16}, right, p.dim);
        auto at = [&](size_t i, size_t n) { return q.x + q.w * (float)(kPoints - n + i) / (float)(kPoints - 1); }; auto up = [&](double v) { return q.bottom() - q.h * (float)std::clamp(v / k.top, 0.0, 1.0); };
        auto draw = [&](const std::vector<double>& v, ui::Color col, float wash) { std::vector<D2D1_POINT_2F> pts; for (size_t i = 0; i < v.size(); ++i) pts.push_back({at(i, v.size()), up(v[i])}); col.a = wash; auto edge = col; edge.a = 1; c.area(pts, q.bottom(), col, edge); };
        draw(k.a, one, k.b.empty() ? .16f : .08f); if (!k.b.empty()) draw(k.b, two, .08f);
        float mx = dip(mouse_.x), my = dip(mouse_.y); if (!r.contains(mx, my) || k.a.empty()) return;
        auto n = k.a.size(); auto i = (ptrdiff_t)std::lround((mx - q.x) / q.w * (kPoints - 1)) - (ptrdiff_t)(kPoints - n); if (i < 0 || i >= (ptrdiff_t)n) return;
        float x = at((size_t)i, n); c.line(x, q.y, x, q.bottom(), p.dim); auto dot = [&](double v, ui::Color col) { c.fill({x - 5, up(v) - 5, 10, 10}, p.panel, 5); c.fill({x - 4, up(v) - 4, 8, 8}, col, 4); }; dot(k.a[(size_t)i], one); if (!k.b.empty()) dot(k.b[(size_t)i], two);
        size_t ago = (n - 1 - (size_t)i) * (size_t)interval_ / 1000; std::wstring s = ago ? std::format(L"{} s ago:  ", ago) : L"now:  "; s += k.b.empty() ? k.show(k.a[(size_t)i]) : std::format(L"{} {},  {} {}", k.an, k.show(k.a[(size_t)i]), k.bn, k.show(k.b[(size_t)i]));
        float w = c.measure(s, tiny) + 18; float tx = std::clamp(x - w / 2, r.x + 6, r.right() - w - 6); Rect tip{tx, q.y - 2, w, 22}; c.fill(tip, p.control, 5); c.frame(tip, p.border, 1, 5); ui::Font mid = tiny; mid.align = ui::Align::Center; c.text(s, tip, mid, p.text);
    }
    void paint(ui::Canvas& c) override {
        auto& p = colors(); auto w = c.width(), h = c.height(); ui::Font f; f.size = 12; c.fill({0, 0, w, kTop}, p.panel); c.line(0, kTop, w, kTop, p.border);
        if (tab_ == 0) { auto v = charts(); float cw = (w - 36) / 2, ch = (h - kTop - 36) / 2; for (int i = 0; i < 4; ++i) chart(c, v[(size_t)i], {12 + (cw + 12) * (float)(i % 2), kTop + 12 + (ch + 12) * (float)(i / 2), cw, ch}); }
        if (tab_ == 1) {
            Rect q{14, kTop + 9, 256, 30}; c.fill(q, p.control, 6); c.frame(q, GetFocus() == find_ ? p.accent : p.border, 1, 6); auto t = past_.empty() ? monitor::Totals{} : past_.back(); ULONGLONG up = GetTickCount64() / 60000;
            c.text(all_.empty() ? L"Reading…" : std::format(L"{} programs   ·   processor {:.0f}%   ·   memory {} of {}   ·   on for {} h {} min", rows_.size(), t.cpu, formatBytes(t.memoryUsed), formatBytes(t.memoryTotal), up / 60, up % 60), {16, h - kFoot, w - 32, kFoot}, f, p.dim);
        }
        if (tab_ == 2) c.text(L"Programs that start when you sign in. Switching one off here can always be undone, also by uninstalling WinCore.", {16, kTop + 10, w - 32, 24}, f, p.dim);
        if (tab_ == 3) {
            bool on = game::active(); ui::Font t; t.size = 18; t.weight = 600; c.text(on ? L"Game Mode is on" : L"Game Mode is off", {24, kTop + 16, w - 48, 26}, t, on ? p.good : p.text); c.text(L"Changes a few settings while you play and puts them back afterwards. Windows' security is never touched.", {24, kTop + 46, w - 48, 20}, f, p.dim);
            float y = kTop + 84 + 108; ui::Font s = f; s.weight = 600; c.text(L"Give these programs a lower priority while playing", {24, y + 6, 340, 18}, s, p.text); c.text(L"Only programs you add. They keep running.", {24, y + 24, 340, 18}, f, p.dim);
            Rect names{23, y + 47, 342, std::max(60.f, h - y - 48 - 64) + 2}; c.frame(names, p.border, 1, 4); if (bool none = calm_.empty(); IsWindowVisible(calmList_) == (BOOL)none) show(calmList_, !none); if (calm_.empty()) { ui::Font m = f; m.align = ui::Align::Center; c.text(L"None", names, m, p.dim); }
            Rect box{400, kTop + 84, w - 424, h - kTop - 84 - 76}; c.fill(box, p.panel, 8); c.text(said_.empty() ? L"What it does" : L"What happened", {box.x + 16, box.y + 12, box.w - 32, 20}, s, p.text); ui::Font b = f; b.wrap = true; b.top = true; float by = box.y + 40;
            std::vector<std::wstring> lines = said_; if (lines.empty()) { lines = {L"Nothing runs faster than your hardware allows. These settings remove tiny disturbances.", L"Everything is written down before it is changed, so it is put back even after a crash or a restart.", L"Game Mode stays on until you stop it."}; if (!IsWindowEnabled(plan_) && !on) lines.insert(lines.begin(), L"This computer does not offer the High performance power plan, so that switch is off."); }
            for (auto& l : lines) { float lh = c.measureHeight(l, b, box.w - 48); if (by + lh > box.bottom() - 8) break; c.fill({box.x + 17, by + 6, 4, 4}, p.dim, 2); c.text(l, {box.x + 30, by, box.w - 48, lh + 2}, b, p.text); by += lh + 8; }
        }
    }
    std::optional<LRESULT> notify(NMHDR* n) override {
        if (n->code == LVN_GETDISPINFOW) {
            auto* d = reinterpret_cast<NMLVDISPINFOW*>(n); auto i = (size_t)d->item.iItem; std::wstring s;
            if (n->idFrom == Programs && i < rows_.size()) { auto& p = all_[rows_[i]]; if (d->item.mask & LVIF_IMAGE) { int k = icons_->systemIndex(p.path.empty() ? L"x.exe" : p.path, false); d->item.iImage = k < 0 ? I_IMAGENONE : k; }
                switch (d->item.iSubItem) { case 0: s = p.name; break; case 1: s = p.cpu < .05 ? L"0%" : std::format(L"{:.1f}%", p.cpu); break; case 2: s = formatBytes(p.memory); break; case 3: s = p.disk ? monitor::formatSpeed(p.disk) : L""; break; case 4: s = p.user; break; case 5: s = std::to_wstring(p.pid); break; } }
            if (n->idFrom == Startup && i < startup_.size()) { auto& a = startup_[i]; switch (d->item.iSubItem) { case 0: s = a.name; break; case 1: s = a.on ? a.why.empty() ? L"On" : L"On (for all users)" : a.why; break; case 2: s = a.source; break; case 3: s = a.command; break; } }
            if (n->idFrom == Calm && i < calm_.size()) s = calm_[i];
            ui::giveText(d, s); return 0;
        }
        if (n->idFrom == Programs) switch (n->code) {
            case LVN_COLUMNCLICK: { int c = reinterpret_cast<NMLISTVIEW*>(n)->iSubItem; if (c == sort_) desc_ = !desc_; else { sort_ = c; desc_ = c >= 1 && c <= 3; } arrange(); return 0; }
            case LVN_ITEMCHANGED: if (!switching_) EnableWindow(end_, chosen() != nullptr); return 0;
            case NM_RCLICK: if (auto* s = chosen()) { auto p = *s; POINT at; GetCursorPos(&at); int k = ui::menu(h_, at, {{1, L"End program"}, {2, L"Show its file"}, {3, L"Copy its path"}}, {}, p.path.empty() ? std::vector{2, 3} : std::vector<int>{});
                if (k == 1) end(); if (k == 2) { if (auto r = runProgram(join(exeFolder(), L"wincore-files.exe"), {L"--select", p.path}); !r) ui::tell(h_, L"The folder did not open", r.error().text(), true); } if (k == 3) ui::copyText(h_, p.path); } return 0;
        }
        if (n->idFrom == Startup) { if (n->code == LVN_ITEMCHANGED) { startupButtons(); return 0; } if (n->code == LVN_ITEMACTIVATE) { if (IsWindowEnabled(switch_)) switchStartup(); return 0; } }
        return {};
    }
    void command(int id, int code, HWND from) override {
        if (from == find_) { if (code == EN_CHANGE) { filter_ = trim(ui::textOf(find_)); arrange(); repaint(); } else if (code == EN_SETFOCUS || code == EN_KILLFOCUS) repaint(); return; }
        if (id >= TabLive && id <= TabGame) { choose(id - TabLive); return; }
        switch (id) {
            case End: end(); break; case Switch: switchStartup(); break; case WindowsPage: if (auto r = openWithShell(L"ms-settings:startupapps", {}, nullptr, h_); !r) ui::tell(h_, L"Windows Settings did not open", r.error().text(), true); break;
            case Plan: set(L"game.powerPlan", !Config::load().on(L"game.powerPlan")); break; case Awake: set(L"game.keepAwake", !Config::load().on(L"game.keepAwake")); break; case Pause: set(L"game.pauseIndexing", !Config::load().on(L"game.pauseIndexing")); break;
            case AddCalm: addCalm(); break; case RemoveCalm: if (auto s = ui::selectedRows(calmList_); !s.empty() && (size_t)s[0] < calm_.size()) { calm_.erase(calm_.begin() + s[0]); saveCalm(); } break; case Play: play(); break;
        }
    }
    bool key(UINT vk) override {
        if (GetKeyState(VK_CONTROL) < 0 && vk >= '1' && vk <= '4') { choose((int)(vk - '1')); return true; }
        if (GetKeyState(VK_CONTROL) < 0 && vk == 'F' && tab_ == 1) { SetFocus(find_); return true; }
        if (vk == VK_F5 && tab_ == 2) { loadStartup(); return true; }
        if (vk == VK_DELETE && GetFocus() == list_) { end(); return true; }
        if (vk == VK_ESCAPE && GetFocus() == find_ && !filter_.empty()) { ui::setText(find_, L""); return true; }
        return false;
    }
    LRESULT handle(UINT m, WPARAM w, LPARAM l) override {
        switch (m) {
            case WM_SIZE: { std::scoped_lock g(m_); asleep_ = w == SIZE_MINIMIZED; } cv_.notify_all(); break;
            case WM_MOUSEMOVE: mouse_ = {GET_X_LPARAM(l), GET_Y_LPARAM(l)}; if (!tracking_) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h_, 0}; tracking_ = TrackMouseEvent(&t); } if (tab_ == 0) repaint(); return 0;
            case WM_MOUSELEAVE: mouse_ = {-1, -1}; tracking_ = false; if (tab_ == 0) repaint(); return 0;
            case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {px(760), px(560)}; return 0;
            case WM_CLOSE:
                if (game::active() && !programRunning(L"hub")) { auto a = ui::question(h_, L"Game Mode is still on", L"The changed settings stay until you stop it. Without this window, the screen may turn off again by itself.", L"Stop Game Mode", L"Leave it on"); if (a == ui::Answer::Cancel) return 0; if (a == ui::Answer::First) game::stop(); }
                DestroyWindow(h_); return 0;
            case WM_DESTROY: PostQuitMessage(0); return 0;
        }
        return Window::handle(m, w, l);
    }
};

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    auto args = commandArgs(); int tab = 0; bool pin = false;
    for (size_t i = 0; i < args.size(); ++i) { if (args[i] == L"--pin") pin = true; else if (args[i] == L"--tab" && i + 1 < args.size()) tab = std::clamp(_wtoi(args[++i].c_str()), 0, 3); }
    std::unique_ptr<MonitorWindow> w;
    return ui::runApp(L"monitor", [&] { w = std::make_unique<MonitorWindow>(tab, pin); return w->open(); });
}
