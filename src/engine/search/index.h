// The file index: names, sizes and dates of all files in the chosen folders, held in memory and searched in parallel.
#pragma once
#include "query.h"
#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>
namespace wc::search {

struct Rules {                                  // what to index
    std::vector<std::wstring> roots;            // "C:\", "D:\Work"
    std::vector<std::wstring> excludePaths;     // lower case full paths
    std::unordered_set<std::wstring> excludeNames;   // lower case folder or file names
    bool hidden = false;
    // %VARIABLES% are expanded; an item with a backslash is a path, any other is a name. No folders: all fixed drives.
    static Rules make(const std::vector<std::wstring>& folders, const std::vector<std::wstring>& exclude, bool hidden);
    bool skip(std::wstring_view name, DWORD attributes, bool link) const;
    bool skipPath(std::wstring_view path) const;
    uint64_t fingerprint() const;               // changes when a saved index no longer fits
};

struct Hit { std::wstring path; bool folder = false; uint64_t size = 0, modified = 0; int score = 0; };
struct Found { std::vector<Hit> hits; uint64_t total = 0; bool stopped = false; };

class Index {
public:
    Index();
    // Reads all folders. stop is checked often. calm: one thread at background priority.
    void scan(const Rules& rules, const std::atomic<bool>& stop, bool calm);
    // Looks again at these folders (after change notifications) and applies what is different.
    void refresh(const std::vector<std::wstring>& folders, const Rules& rules, const std::atomic<bool>& stop);
    Found find(const Query& q, size_t max, const std::function<bool()>& cancelled = {}) const;
    uint64_t count() const { return live_.load(std::memory_order_relaxed); }
    uint64_t bytes() const;

    Status save(const std::wstring& file, uint64_t fingerprint) const;
    Status load(const std::wstring& file, uint64_t fingerprint);   // refuses damaged, old or differently configured files
    void swap(Index& other);
private:
    // Parents always come before their children. That lets one forward pass spread deletions and rebuild folder keys.
    struct Entry { uint32_t name, parent; uint64_t size; uint64_t modified; uint16_t length; uint16_t flags; uint32_t pad; };
    enum : uint16_t { kFolder = 1, kDead = 2, kFancy = 4, kRoot = 8 };   // fancy: name has characters beyond ASCII
    static constexpr uint32_t kNone = UINT32_MAX;
    mutable std::shared_mutex lock_;
    std::vector<Entry> e_;
    std::string names_;
    std::unordered_map<uint64_t, uint32_t> folders_;   // hash of the lower-case path -> entry
    std::atomic<uint64_t> live_{0};
    uint64_t dead_ = 0;

    uint32_t add(uint32_t parent, uint64_t parentKey, std::string_view name, uint16_t flags, uint64_t size, uint64_t modified);
    std::string_view nameAt(const Entry& e) const { return {names_.data() + e.name, e.length}; }
    std::wstring pathOf(uint32_t i) const;
    static uint64_t childKey(uint64_t parent, std::string_view name);
    static uint64_t rootKey(std::wstring_view root);
    uint32_t findFolder(const std::wstring& path) const;
    void walk(std::vector<std::pair<uint32_t, std::wstring>> start, const Rules& rules, const std::atomic<bool>& stop, bool calm);
    void spreadDeaths();
    void compact();
    void rebuildFolders();
    bool matches(const Query& q, const Entry& e, uint32_t i, uint32_t inFolder, int& score) const;
};
}
