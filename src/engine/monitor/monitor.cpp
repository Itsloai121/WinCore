#include "monitor.h"
#include "core/log.h"
#include "core/text.h"
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <pdh.h>
#include <psapi.h>
#include <sddl.h>
#include <wtsapi32.h>
#include <algorithm>
#include <cmath>
#include <format>
namespace wc::monitor {
struct MemoryNow : PROCESS_MEMORY_COUNTERS { SIZE_T privateUsage, privateWorkingSet; ULONG64 sharedCommit; };   // PROCESS_MEMORY_COUNTERS_EX2, which older SDK settings hide
static uint64_t num(const FILETIME& f) { return (uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime; }
Sampler::Sampler(bool disks) {
    if (!disks || PdhOpenQueryW(nullptr, 0, &query_)) { query_ = nullptr; return; }
    PDH_STATUS a = PdhAddEnglishCounterW(query_, L"\\PhysicalDisk(_Total)\\% Idle Time", 0, &idleCounter_), b = PdhAddEnglishCounterW(query_, L"\\PhysicalDisk(_Total)\\Disk Read Bytes/sec", 0, &read_), c = PdhAddEnglishCounterW(query_, L"\\PhysicalDisk(_Total)\\Disk Write Bytes/sec", 0, &write_);
    if (a || b || c) { logWarn(L"Windows gives no disk numbers ({:x})", (DWORD)(a ? a : b ? b : c)); PdhCloseQuery(query_); query_ = nullptr; }
    else PdhCollectQueryData(query_);
}
Sampler::~Sampler() { if (query_) PdhCloseQuery(query_); }
Totals Sampler::totals() {
    Totals t; FILETIME i, k, u;
    if (GetSystemTimes(&i, &k, &u)) { uint64_t idle = num(i), all = num(k) + num(u); if (busy_ && all > busy_) t.cpu = std::clamp(100.0 * (1.0 - (double)(idle - idle_) / (double)(all - busy_)), 0.0, 100.0); idle_ = idle; busy_ = all; }   // kernel time contains idle time
    MEMORYSTATUSEX m{sizeof m}; if (GlobalMemoryStatusEx(&m)) { t.memoryTotal = m.ullTotalPhys; t.memoryUsed = m.ullTotalPhys - m.ullAvailPhys; t.commitLimit = m.ullTotalPageFile; t.commitUsed = m.ullTotalPageFile - m.ullAvailPageFile; }
    if (query_ && !PdhCollectQueryData(query_)) {
        auto get = [](void* c, double& out) { PDH_FMT_COUNTERVALUE v{}; if (PdhGetFormattedCounterValue(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, nullptr, &v)) return false; out = v.doubleValue; return true; };
        double idle, r, w; if (get(idleCounter_, idle)) t.disk = std::clamp(100 - idle, 0.0, 100.0); if (get(read_, r)) t.diskRead = (uint64_t)std::max(0.0, r); if (get(write_, w)) t.diskWrite = (uint64_t)std::max(0.0, w);
    }
    MIB_IF_TABLE2* table = nullptr; auto now = GetTickCount64();
    if (!GetIfTable2(&table)) {
        uint64_t in = 0, out = 0; std::unordered_map<uint64_t, Net> next;
        for (ULONG n = 0; n < table->NumEntries; ++n) {
            auto& r = table->Table[n]; if (!r.InterfaceAndOperStatusFlags.HardwareInterface || r.InterfaceAndOperStatusFlags.FilterInterface) continue;   // others count the same bytes again
            Net x{r.InOctets, r.OutOctets}; next[r.InterfaceLuid.Value] = x;
            if (auto p = net_.find(r.InterfaceLuid.Value); p != net_.end() && x.in >= p->second.in && x.out >= p->second.out) { in += x.in - p->second.in; out += x.out - p->second.out; }
        }
        FreeMibTable(table); if (netAt_ && now > netAt_) { t.netDown = in * 1000 / (now - netAt_); t.netUp = out * 1000 / (now - netAt_); } net_ = std::move(next); netAt_ = now;
    }
    return t;
}
std::vector<Process> Sampler::processes() {
    std::vector<Process> v; DWORD level = 1, count = 0; WTS_PROCESS_INFO_EXW* p = nullptr;
    if (!WTSEnumerateProcessesExW(WTS_CURRENT_SERVER_HANDLE, &level, WTS_ANY_SESSION, (LPWSTR*)&p, &count)) { logWarn(L"Windows gave no list of programs ({})", GetLastError()); return v; }
    auto now = GetTickCount64(); auto took = now - processesAt_; static const double cores = (double)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS); std::unordered_map<DWORD, Seen> next; v.reserve(count);
    for (DWORD n = 0; n < count; ++n) {
        auto& x = p[n]; if (!x.ProcessId) continue;   // the idle process
        Process o; o.pid = x.ProcessId; o.session = x.SessionId; o.threads = x.NumberOfThreads; o.name = x.pProcessName ? x.pProcessName : L"?"; o.memory = x.WorkingSetSize;
        Seen s{(uint64_t)x.UserTime.QuadPart + (uint64_t)x.KernelTime.QuadPart, 0, o.name, {}}; auto f = seen_.find(o.pid); bool known = f != seen_.end() && f->second.name == o.name && s.cpu >= f->second.cpu;
        if (Handle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, o.pid)); h) {
            MemoryNow m{}; IO_COUNTERS io{};
            if (GetProcessMemoryInfo(h.get(), &m, sizeof m) && m.privateWorkingSet) o.memory = m.privateWorkingSet;   // the number Task Manager shows; newer Windows only
            else if (PROCESS_MEMORY_COUNTERS c{}; GetProcessMemoryInfo(h.get(), &c, sizeof c)) o.memory = c.WorkingSetSize;
            if (known) s.path = f->second.path; else { wchar_t path[1024]; DWORD len = 1024; if (QueryFullProcessImageNameW(h.get(), 0, path, &len)) s.path = path; }
            if (GetProcessIoCounters(h.get(), &io)) s.io = io.ReadTransferCount + io.WriteTransferCount;
        }
        o.path = s.path; if (took && known) { o.cpu = std::min(100.0, (double)(s.cpu - f->second.cpu) / 10000.0 / (double)took / cores * 100); if (s.io >= f->second.io && f->second.io) o.disk = (s.io - f->second.io) * 1000 / took; }
        if (x.pUserSid && IsValidSid(x.pUserSid)) {
            auto& name = users_[std::string(static_cast<const char*>(x.pUserSid), GetLengthSid(x.pUserSid))];
            if (name.empty()) { wchar_t a[256], d[256]; DWORD na = 256, nd = 256; SID_NAME_USE use; name = LookupAccountSidW(nullptr, x.pUserSid, a, &na, d, &nd, &use) ? a : L"?"; }
            o.user = name;
        }
        next.emplace(o.pid, std::move(s)); v.push_back(std::move(o));
    }
    WTSFreeMemoryExW(WTSTypeProcessInfoLevel1, p, count); seen_ = std::move(next); processesAt_ = now; return v;
}
std::wstring processorName() {
    wchar_t s[128]{}; DWORD n = sizeof s; if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, s, &n)) return L"Processor"; return trim(s);
}
double niceTop(double x) {
    if (!(x > 0)) return 1;
    double p = std::pow(10, std::floor(std::log10(x))); for (double m : {1.0, 2.0, 5.0, 10.0}) if (m * p >= x * 0.999999) return m * p; return 10 * p;
}
std::wstring formatSpeed(uint64_t b) { return formatBytes(b) + L"/s"; }
}
