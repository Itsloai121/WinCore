#include "supervisor.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/system.h"
#include <algorithm>
namespace wc::hub {
bool CrashLimit::mayRestart(ULONGLONG now) { times_.push_back(now); while (times_.front() + 5 * 60 * 1000 < now) times_.pop_front(); return times_.size() < 3; }
std::vector<Part> standardParts() { return {{L"bar", join(exeFolder(), L"wincore-bar.exe"), {}, L"bar.enabled"}, {L"search", join(exeFolder(), L"wincore-search.exe"), {L"--background"}, L"search.enabled"}}; }
Supervisor::Supervisor(std::vector<Part> parts, std::function<void()> changed) : changed_(std::move(changed)) { for (auto& p : parts) { runs_.push_back(std::make_unique<Run>()); runs_.back()->part = std::move(p); runs_.back()->changed = &changed_; } }
Supervisor::~Supervisor() { for (auto& r : runs_) release(*r); }
void Supervisor::release(Run& r) { if (r.wait) UnregisterWaitEx(r.wait, INVALID_HANDLE_VALUE); r.wait = nullptr; r.process.reset(); r.pid = 0; }   // waits for a callback that is running right now
void Supervisor::start(Run& r) {
    if (programRunning(r.part.name)) { r.state = State::Elsewhere; return; }
    auto p = runProgram(r.part.program, r.part.args); if (!p) { logError(L"{} did not start: {}", r.part.name, p.error().text()); r.state = State::GaveUp; return; }
    r.process = std::move(*p); r.pid = GetProcessId(r.process.get()); r.state = State::Running; logInfo(L"{} started as process {}", r.part.name, r.pid);
    RegisterWaitForSingleObject(&r.wait, r.process.get(), [](PVOID c, BOOLEAN) { (*static_cast<Run*>(c)->changed)(); }, &r, INFINITE, WT_EXECUTEONLYONCE);
}
void Supervisor::ended(Run& r, DWORD code) {
    if (!r.wanted) { r.state = State::Off; return; }
    if (!code) { r.state = State::Closed; return; }
    if (!r.limit.mayRestart(GetTickCount64())) { logError(L"{} ended with error {:#x} for the third time in five minutes and stays off", r.part.name, code); r.state = State::GaveUp; return; }
    logWarn(L"{} ended with error {:#x} and is started again", r.part.name, code); start(r);
}
void Supervisor::check() {
    for (auto& r : runs_) {
        if (r->process) { DWORD code = 0; if (WaitForSingleObject(r->process.get(), 0) != WAIT_OBJECT_0) continue; GetExitCodeProcess(r->process.get(), &code); release(*r); ended(*r, code); }
        else if (r->state == State::Elsewhere && !programRunning(r->part.name)) { r->state = State::Off; if (r->wanted) start(*r); }
    }
}
void Supervisor::apply(const Config& c) {
    for (auto& r : runs_) {
        bool want = c.on(r->part.setting); if (want == r->wanted) continue; r->wanted = want;
        if (want) { if (!r->process) start(*r); } else { r->limit.forget(); if (!r->process) r->state = State::Off; }   // the part reads the settings too and ends by itself
    }
    check();
}
void Supervisor::retry(const std::wstring& n) { for (auto& r : runs_) if (r->part.name == n && r->wanted && !r->process) { r->limit.forget(); start(*r); } }
Supervisor::State Supervisor::state(const std::wstring& n) const { for (auto& r : runs_) if (r->part.name == n) return r->state; return State::Off; }
bool Supervisor::anyElsewhere() const { return std::ranges::any_of(runs_, [](auto& r) { return r->state == State::Elsewhere; }); }
void Supervisor::stopAll(DWORD ms) {
    for (auto& r : runs_) { r->wanted = false; if (r->process) askToQuit(r->pid); }
    for (auto& r : runs_) { if (r->process) WaitForSingleObject(r->process.get(), ms); r->state = State::Off; release(*r); }
}

static std::wstring startsFile() { return join(dataDir(), L"starts.json"); }
int beginStart() {
    int n = 0; if (auto t = readFile(startsFile(), 4096)) if (auto j = Json::parse(*t)) n = std::clamp((*j)[L"unfinished"].integer(), 0, 100);
    Json j = Json::object(); j.set(L"unfinished", n + 1); (void)writeFileAtomic(startsFile(), j.dump()); return n;
}
void startWentWell() { DeleteFileW(startsFile().c_str()); }
}
