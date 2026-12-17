// Runs the parts of WinCore that stay on (bar, background search) as separate programs. One that crashes is started
// again, but not forever; the others never notice.
#pragma once
#include "core/config.h"
#include <deque>
namespace wc::hub {
class CrashLimit {                                // 3 crashes within 5 minutes are too many
public:
    bool mayRestart(ULONGLONG now);               // call once per crash
    void forget() { times_.clear(); }
private:
    std::deque<ULONGLONG> times_;
};
struct Part { std::wstring name, program; std::vector<std::wstring> args; std::wstring setting; };   // name: what the program passes to claimProgram()
std::vector<Part> standardParts();

class Supervisor {
public:
    enum class State { Off, Running, Elsewhere, Closed, GaveUp };   // Elsewhere: started by someone else. Closed: it ended itself without an error
    // changed is called on another thread whenever a part ends; call check() then, on the thread that owns this.
    Supervisor(std::vector<Part> parts, std::function<void()> changed);
    ~Supervisor();
    Supervisor(const Supervisor&) = delete; Supervisor& operator=(const Supervisor&) = delete;
    void apply(const Config& c);                  // starts what is switched on
    void check();
    void retry(const std::wstring& name);
    State state(const std::wstring& name) const;
    bool anyElsewhere() const;                    // then check() is worth calling now and then
    void stopAll(DWORD waitMs);                   // asks politely
private:
    struct Run { Part part; bool wanted = false; State state = State::Off; DWORD pid = 0; Handle process; HANDLE wait = nullptr; CrashLimit limit; std::function<void()>* changed = nullptr; };
    std::vector<std::unique_ptr<Run>> runs_; std::function<void()> changed_;
    void start(Run& r); void ended(Run& r, DWORD code); static void release(Run& r);
};

// Counts starts that did not end well, so that WinCore opens in Safe Mode after three in a row.
int beginStart();                                 // how many bad starts came just before this one
void startWentWell();
inline constexpr int kBadStarts = 3;
}
