// Loads file and app icons on its own thread, so a slow disk or shell extension never holds up a window.
#pragma once
#include "window.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <thread>
#include <unordered_set>
namespace wc::ui {
class Icons {
public:
    // ready runs on the window's thread after new icons arrived.
    Icons(std::shared_ptr<Dispatcher> window, std::function<void()> ready);
    ~Icons();
    // All of these answer at once with what is known, and null (or -1) while the icon is still loading.
    HICON file(const std::wstring& path, bool folder);          // 32 units; one icon per file type, programs have their own
    int systemIndex(const std::wstring& path, bool folder);     // position in Windows' shared image list; a plain page or folder while loading
    int placeIndex(const std::wstring& path);                   // the same for drives and special folders, with their own icon; empty: This PC
    HBITMAP app(const std::wstring& id, int px);                // id: name inside the shell's Apps folder, or the path of a program
    HBITMAP thumbnail(const std::wstring& path, int px);        // what Explorer would show for this file
    static HIMAGELIST systemImages(bool large);
    // Old icons are freed when there are very many. Canvases that keep copies must forget them when this number changes.
    unsigned generation() const { return generation_; }
private:
    unsigned generation_ = 0;
    void clear();
    struct Job { std::wstring key, path; int kind = 0, px = 0; bool folder = false; };
    struct Loaded { HICON icon = nullptr; int index = -1; HBITMAP bitmap = nullptr; };
    std::shared_ptr<Dispatcher> window_; std::function<void()> ready_;
    std::unordered_map<std::wstring, Loaded> done_;             // window thread only
    std::mutex m_; std::condition_variable cv_; std::deque<Job> jobs_; bool stop_ = false; std::jthread thread_;
    const Loaded& get(Job j);
    const Loaded& type(const std::wstring& path, bool folder);
    void run();
};
void paintWithoutFlicker(HWND control);                         // paints a classic control in memory first, then shows it whole
}
