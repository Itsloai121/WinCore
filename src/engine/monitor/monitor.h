// Live numbers about this computer. Only documented Windows interfaces, no driver and no administrator rights.
#pragma once
#include "core/win.h"
#include <deque>
#include <unordered_map>
namespace wc::monitor {
struct Totals {
    double cpu = 0;                                  // percent
    uint64_t memoryUsed = 0, memoryTotal = 0, commitUsed = 0, commitLimit = 0;
    double disk = -1;                                // percent of the time a disk was busy; negative: Windows does not say
    uint64_t diskRead = 0, diskWrite = 0, netDown = 0, netUp = 0;   // bytes per second
};
struct Process {
    DWORD pid = 0, session = 0, threads = 0; std::wstring name, user, path; double cpu = 0; uint64_t memory = 0, disk = 0;   // disk: bytes per second, only for programs we may look at
};
class Sampler {                                      // use one from one thread; the first answers have no speeds yet
public:
    explicit Sampler(bool disks = true); ~Sampler();   // without disks it needs much less memory
    Sampler(const Sampler&) = delete; Sampler& operator=(const Sampler&) = delete;
    Totals totals();
    std::vector<Process> processes();
private:
    struct Net { uint64_t in = 0, out = 0; }; struct Seen { uint64_t cpu = 0, io = 0; std::wstring name, path; };
    uint64_t idle_ = 0, busy_ = 0; ULONGLONG netAt_ = 0, processesAt_ = 0; std::unordered_map<uint64_t, Net> net_; std::unordered_map<DWORD, Seen> seen_; std::unordered_map<std::string, std::wstring> users_;
    void *query_ = nullptr, *idleCounter_ = nullptr, *read_ = nullptr, *write_ = nullptr;
};
std::wstring processorName();
double niceTop(double largest);                      // a round number at or above, for the top of a chart
std::wstring formatSpeed(uint64_t bytesPerSecond);
}
