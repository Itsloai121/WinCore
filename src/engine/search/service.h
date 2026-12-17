// Keeps the index current in the background, and lets other WinCore programs of the same user ask it questions.
#pragma once
#include "core/json.h"
#include "index.h"
#include <thread>
namespace wc::search {

class Service {
public:
    ~Service() { stop(); }
    void start(Rules rules, std::wstring file);   // loads the saved index at once, then checks the disk
    void stop();                                  // saves
    void pause(bool on);                          // Game Mode: no disk work while paused, searching still works
    void rescan();
    const Index& index() const { return index_; }
    bool scanning() const { return scanning_; }
    bool ready() const { return ready_; }
    void onChange(std::function<void()> fn) { changed_ = std::move(fn); }   // called from the service thread
private:
    Index index_; Rules rules_; std::wstring file_;
    std::jthread thread_; Handle stopEvent_, wake_;
    std::atomic<bool> stop_{false}, paused_{false}, scanning_{false}, ready_{false}, again_{false};
    std::function<void()> changed_;
    void run();
};

// Named pipe limited to the current user on this computer. One question, one answer, both JSON.
class PipeServer {
public:
    ~PipeServer() { stop(); }
    Status start(std::function<Json(const Json&)> answer);
    void stop();
private:
    std::jthread thread_; Handle stopEvent_; Handle pipe_;
    void run(std::function<Json(const Json&)> answer);
};
Result<Json> ask(const Json& question, DWORD timeoutMs = 3000);
std::wstring pipeName();

Json answerQuery(const Service& s, const Json& question);   // {"q": "...", "max": 100}
}
