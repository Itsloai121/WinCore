// Measures a drive or folder and answers "what is taking the space?". Reads only names and sizes, never file contents.
#pragma once
#include "core/win.h"
#include <atomic>
#include <mutex>
namespace wc::disk {
inline constexpr uint32_t kNone = UINT32_MAX;
struct Node {
    uint64_t size = 0, used = 0;                 // logical size, and space taken on the disk; folders: everything inside
    uint32_t name = 0, parent = kNone, first = kNone, next = kNone, files = 0;
    uint16_t length = 0, flags = 0;
    bool folder() const { return flags & 1; }
    bool link() const { return flags & 2; }      // shown, but what it points to is not counted
    bool online() const { return flags & 4; }    // OneDrive file that is not on this disk
    bool denied() const { return flags & 8; }    // folder Windows did not let us read
    bool gone() const { return flags & 16; }
};
struct TypeUse { std::wstring type; uint64_t used = 0, files = 0; };

class Tree {
public:
    struct Progress { std::atomic<uint64_t> files{0}, used{0}; };
    // Returns an error only when the folder itself cannot be read; unreadable parts are counted in denied().
    Status scan(const std::wstring& root, const std::atomic<bool>& stop, Progress& progress);
    const Node& at(uint32_t i) const { return n_[i]; }
    uint32_t size() const { return (uint32_t)n_.size(); }
    std::wstring name(uint32_t i) const;
    std::wstring path(uint32_t i) const;
    std::vector<uint32_t> children(uint32_t i) const;                      // biggest first
    std::vector<uint32_t> largest(size_t max) const;                       // files only
    std::vector<TypeUse> types(uint32_t under, size_t max) const;          // by ending, the rest under "other"
    uint32_t denied() const { return denied_; }
    void remove(uint32_t i);                                               // takes it out of the numbers after it left the disk
    uint32_t find(const std::wstring& path) const;
private:
    std::vector<Node> n_; std::string names_; std::wstring root_; uint32_t denied_ = 0;
    uint32_t add(uint32_t parent, std::string_view name, uint64_t size, uint64_t used, uint16_t flags);
};

struct DuplicateGroup { uint64_t size = 0; std::vector<uint32_t> files; uint64_t wasted() const { return size * (files.size() - 1); } };
struct DuplicateProgress { std::atomic<uint64_t> bytes{0}, total{0}; };
// Same size, then same first 64 KB, then the same SHA-256 of everything. Hard links (one file with two names) and
// files that are only online are left out. Reads from the disk, so it can take a while.
std::vector<DuplicateGroup> findDuplicates(const Tree& t, uint64_t minSize, const std::atomic<bool>& stop, DuplicateProgress& progress);

struct Tile { float x, y, w, h; };
// Squarified treemap: areas in proportion to the sizes (biggest first), as close to squares as possible.
std::vector<Tile> treemap(const std::vector<double>& sizes, Tile area);
}
