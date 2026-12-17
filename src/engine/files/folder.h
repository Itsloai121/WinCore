// What a file window shows: folder contents in order, changes as they happen, and details of one file.
#pragma once
#include "core/win.h"
#include <atomic>
#include <mutex>
#include <thread>
namespace wc::files {
struct Item {
    std::wstring name; uint64_t size = 0, modified = 0; DWORD attributes = 0; std::wstring where;   // where: full path, only for search results and drives
    bool folder() const { return attributes & FILE_ATTRIBUTE_DIRECTORY; }
};
enum class Sort { Name, Size, Type, Modified };
Result<std::vector<Item>> readFolder(const std::wstring& path, bool hidden, const std::atomic<bool>& stop);
int compareNames(std::wstring_view a, std::wstring_view b);               // "file 9" before "file 10", in the user's language
void sortItems(std::vector<Item>& v, Sort by, bool descending);           // folders always first
std::wstring typeText(const Item& i);                                     // "Folder", "PDF file", "File"
std::vector<Item> drives();                                               // may wait for sleeping or network drives
// Asks the running search index, or reads the folder when it is not running. where: empty means all drives.
struct Found { std::vector<Item> items; uint64_t total = 0; bool indexed = false; std::wstring problem; };
Found findItems(const std::wstring& where, const std::wstring& text, size_t max, bool hidden, const std::atomic<bool>& stop);

struct Details { std::vector<std::pair<std::wstring, std::wstring>> facts; std::wstring text; };   // text: beginning of a text file
Details details(const std::wstring& path);                                // needs COM; never downloads online-only files
std::wstring textPreview(std::string_view start, bool& isText);

// Calls fn (on its own thread) after something in the folder changed. Bursts become one call.
class FolderWatch {
public:
    ~FolderWatch() { stop(); }
    void start(const std::wstring& path, std::function<void()> fn);
    void stop();
private: std::jthread thread_; Handle quit_;
};
}
