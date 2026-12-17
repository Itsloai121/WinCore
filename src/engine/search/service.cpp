#include "service.h"
#include "core/config.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include <sddl.h>
#include <algorithm>
#include <set>
namespace wc::search {

namespace {
// Watches one root for created, deleted and renamed files. Windows collects events between reads, so reading only every
// two seconds keeps the number of wake-ups low. Size and date changes are not watched: log files would cause constant work.
struct Watch {
    std::wstring root; Handle dir, event; OVERLAPPED ov{}; std::vector<DWORD> buffer = std::vector<DWORD>(256 * 1024);   // 1 MB
    bool armed = false;
    bool open(const std::wstring& r) {
        root = r; event = Handle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        dir = Handle(CreateFileW(longPath(r).c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr));
        return dir && event && arm();
    }
    bool arm() {
        ov = {}; ov.hEvent = event.get(); ResetEvent(event.get());
        return armed = ReadDirectoryChangesW(dir.get(), buffer.data(), (DWORD)(buffer.size() * 4), TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME, nullptr, &ov, nullptr);
    }
    ~Watch() { if (armed) { DWORD n; CancelIoEx(dir.get(), &ov); GetOverlappedResult(dir.get(), &ov, &n, TRUE); } }
};
}

void Service::start(Rules rules, std::wstring file) {
    stop();
    rules_ = std::move(rules); file_ = std::move(file); stop_ = false;
    stopEvent_ = Handle(CreateEventW(nullptr, TRUE, FALSE, nullptr)); wake_ = Handle(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    thread_ = std::jthread([this] { run(); });
}
void Service::stop() {
    if (!thread_.joinable()) return;
    stop_ = true; SetEvent(stopEvent_.get()); thread_.join(); ready_ = false;
}
void Service::pause(bool on) { paused_ = on; if (wake_) SetEvent(wake_.get()); }
void Service::rescan() { again_ = true; if (wake_) SetEvent(wake_.get()); }

void Service::run() {
    const uint64_t print = rules_.fingerprint();
    auto tell = [&] { if (changed_) changed_(); };
    bool loaded = false;
    if (auto r = index_.load(file_, print)) loaded = true;
    else if (r.error().code != ERROR_FILE_NOT_FOUND && r.error().code != ERROR_PATH_NOT_FOUND) logWarn(L"Saved index not used: {}", r.error().text());
    if (loaded) { ready_ = true; logInfo(L"Index loaded: {} items", index_.count()); tell(); }

    // Watching starts before the scan, so nothing that changes during the scan is missed.
    std::vector<std::unique_ptr<Watch>> watches;
    for (auto& r : rules_.roots) {
        if (watches.size() >= 60) break;
        auto w = std::make_unique<Watch>();
        if (w->open(r)) watches.push_back(std::move(w)); else logWarn(L"Changes in {} cannot be watched", r);
    }
    std::set<std::wstring> dirty; bool unsaved = false, lost = false;
    ULONGLONG lastScan = 0, lastSave = GetTickCount64();
    again_ = true;
    auto save = [&] {
        if (auto r = index_.save(file_, print); !r) logWarn(L"Index not saved: {}", r.error().text());
        unsaved = false; lastSave = GetTickCount64();
    };
    while (!stop_) {
        ULONGLONG now = GetTickCount64();
        if (!paused_ && (again_.exchange(false) || (lost && now - lastScan > 5 * 60 * 1000) || now - lastScan > 24ull * 3600 * 1000)) {
            scanning_ = true; lost = false; tell();
            if (!ready_) index_.scan(rules_, stop_, false);          // first time: show results while they come in
            else { Index fresh; fresh.scan(rules_, stop_, true); if (!stop_) index_.swap(fresh); }
            scanning_ = false; lastScan = GetTickCount64();
            if (stop_) { if (!ready_) return; break; }               // never save half an index
            ready_ = true; save(); tell();
            logInfo(L"Index complete: {} items, {} in memory, {} ms", index_.count(), formatBytes(index_.bytes()), lastScan - now);
        }
        std::vector<HANDLE> h{stopEvent_.get(), wake_.get()};
        for (auto& w : watches) if (w->armed) h.push_back(w->event.get());
        DWORD wait = unsaved ? 10 * 60 * 1000 : lost ? 60 * 1000 : 6 * 3600 * 1000;
        if (WaitForMultipleObjects((DWORD)h.size(), h.data(), FALSE, wait) == WAIT_OBJECT_0) break;
        if (WaitForSingleObject(stopEvent_.get(), 2000) == WAIT_OBJECT_0) break;   // let a burst of changes finish
        for (auto& w : watches) {
            if (!w->armed || WaitForSingleObject(w->event.get(), 0) != WAIT_OBJECT_0) continue;
            DWORD n = 0; w->armed = false;
            bool ok = GetOverlappedResult(w->dir.get(), &w->ov, &n, FALSE);
            if (ok && n == 0) { lost = true; logInfo(L"Too many changes at once in {}; it will be read again", w->root); }
            for (auto* p = reinterpret_cast<const uint8_t*>(w->buffer.data()); ok && n;) {
                auto* i = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(p);
                auto folder = parentOf(join(w->root, std::wstring_view(i->FileName, i->FileNameLength / 2)));
                if (!folder.empty() && !rules_.skipPath(folder)) dirty.insert(folder);
                if (!i->NextEntryOffset) break;
                p += i->NextEntryOffset;
            }
            if (!ok || !w->arm()) { logWarn(L"{} is no longer watched", w->root); lost = true; }
        }
        if (!dirty.empty() && !paused_) {
            uint64_t before = index_.count();
            index_.refresh({dirty.begin(), dirty.end()}, rules_, stop_);   // sorted: parents come before their children
            dirty.clear(); unsaved = true;
            if (index_.count() != before) tell();
        }
        if (unsaved && !paused_ && GetTickCount64() - lastSave > 10 * 60 * 1000) save();
    }
    if (unsaved && ready_) save();
}

// ---------------------------------------------------------------- pipe
std::wstring pipeName() {
    DWORD session = 0; ProcessIdToSessionId(GetCurrentProcessId(), &session);
    auto n = sessionName(L"Search"); return std::format(L"\\\\.\\pipe\\WinCore.{}.{}", session, n.substr(n.rfind(L'.') + 1));
}
static std::wstring userSid() {
    Handle t; BYTE b[256]; DWORD n; PWSTR s = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, t.put()) || !GetTokenInformation(t.get(), TokenUser, b, sizeof b, &n)) return {};
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(b)->User.Sid, &s)) return {};
    LocalMem m(s); return s;
}
// One overlapped read or write that also ends when stop is signalled or time runs out.
static bool finish(HANDLE pipe, OVERLAPPED& ov, BOOL started, HANDLE stop, DWORD ms, DWORD& n) {
    if (!started && GetLastError() != ERROR_IO_PENDING) return GetLastError() == ERROR_PIPE_CONNECTED;
    HANDLE h[] = {ov.hEvent, stop};
    if (WaitForMultipleObjects(stop ? 2 : 1, h, FALSE, ms) != WAIT_OBJECT_0) { CancelIoEx(pipe, &ov); GetOverlappedResult(pipe, &ov, &n, TRUE); SetLastError(ERROR_TIMEOUT); return false; }
    return GetOverlappedResult(pipe, &ov, &n, FALSE);
}
static bool transfer(HANDLE pipe, void* data, size_t size, bool write, HANDLE stop, DWORD ms) {
    Handle e(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    for (auto* p = static_cast<char*>(data); size;) {
        OVERLAPPED ov{}; ov.hEvent = e.get(); DWORD n = 0, want = (DWORD)std::min<size_t>(size, 1 << 16);
        BOOL r = write ? WriteFile(pipe, p, want, nullptr, &ov) : ReadFile(pipe, p, want, nullptr, &ov);
        if (!r && GetLastError() != ERROR_IO_PENDING) return false;
        if (!finish(pipe, ov, r, stop, ms, n) || !n) return false;
        p += n; size -= n;
    }
    return true;
}
static constexpr uint32_t kMaxMessage = 8 << 20;
static bool send(HANDLE p, const std::string& s, HANDLE stop, DWORD ms) { uint32_t n = (uint32_t)s.size(); return transfer(p, &n, 4, true, stop, ms) && transfer(p, const_cast<char*>(s.data()), n, true, stop, ms); }
static bool receive(HANDLE p, std::string& s, uint32_t max, HANDLE stop, DWORD ms) {
    uint32_t n = 0;
    if (!transfer(p, &n, 4, false, stop, ms) || n > max) return false;
    s.resize(n); return transfer(p, s.data(), n, false, stop, ms);
}
Status PipeServer::start(std::function<Json(const Json&)> answer) {
    stop();
    auto sid = userSid(); PSECURITY_DESCRIPTOR sd = nullptr;
    // Full access for this user only, no access from low-integrity programs such as browser sandboxes.
    if (sid.empty() || !ConvertStringSecurityDescriptorToSecurityDescriptorW((L"D:P(A;;GA;;;" + sid + L")S:(ML;;NWNR;;;ME)").c_str(), SDDL_REVISION_1, &sd, nullptr)) return fail(L"Could not protect the search connection");
    LocalMem m(sd); SECURITY_ATTRIBUTES sa{sizeof sa, sd, FALSE};
    pipe_ = Handle(CreateNamedPipeW(pipeName().c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS, 1, 1 << 16, 1 << 12, 0, &sa));
    if (!pipe_) return fail(L"Could not open the search connection");
    stopEvent_ = Handle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    thread_ = std::jthread([this, answer = std::move(answer)] { run(answer); });
    return {};
}
void PipeServer::stop() { if (thread_.joinable()) { SetEvent(stopEvent_.get()); thread_.join(); } pipe_.reset(); }
void PipeServer::run(std::function<Json(const Json&)> answer) {
    Handle e(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    while (WaitForSingleObject(stopEvent_.get(), 0) != WAIT_OBJECT_0) {
        OVERLAPPED ov{}; ov.hEvent = e.get(); ResetEvent(e.get()); DWORD n;
        if (finish(pipe_.get(), ov, ConnectNamedPipe(pipe_.get(), &ov), stopEvent_.get(), INFINITE, n)) {
            std::string in;
            if (receive(pipe_.get(), in, 64 * 1024, stopEvent_.get(), 1000)) {   // a client that says nothing is dropped after a second
                auto q = Json::parse(in);
                Json a = q ? answer(*q) : Json::object();
                if (!q) a.set(L"error", L"bad question");
                if (send(pipe_.get(), a.dump(false), stopEvent_.get(), 1000)) { char c; transfer(pipe_.get(), &c, 1, false, stopEvent_.get(), 1000); }   // ends when the client closes
            }
        }
        DisconnectNamedPipe(pipe_.get());
    }
}
Result<Json> ask(const Json& q, DWORD ms) {
    auto name = pipeName(); ULONGLONG end = GetTickCount64() + ms;
    for (;;) {
        Handle p(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
        if (p) {
            std::string out;
            if (!send(p.get(), q.dump(false), nullptr, ms) || !receive(p.get(), out, kMaxMessage, nullptr, ms)) return fail(L"The search program did not answer");
            return Json::parse(out);
        }
        if (GetLastError() != ERROR_PIPE_BUSY || GetTickCount64() > end) return fail(L"The search program is not running");
        WaitNamedPipeW(name.c_str(), 200);
    }
}
Json answerQuery(const Service& s, const Json& question) {
    auto q = parse(question[L"q"].str());
    auto f = s.index().find(q, (size_t)std::clamp(question[L"max"].integer(100), 1, 5000));
    Json a = Json::object(); a.set(L"total", f.total); a.set(L"indexed", s.index().count()); a.set(L"ready", s.ready()); a.set(L"scanning", s.scanning()); a.set(L"problem", q.problem);
    Json& r = a.set(L"hits", Json::array());
    for (auto& h : f.hits) { Json j = Json::object(); j.set(L"p", h.path); j.set(L"d", h.folder); j.set(L"s", h.size); j.set(L"m", std::to_wstring(h.modified)); r.push(std::move(j)); }
    return a;
}
}
