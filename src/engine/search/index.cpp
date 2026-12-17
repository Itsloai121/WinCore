#include "index.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include <algorithm>
#include <array>
#include <condition_variable>
#include <deque>
#include <thread>
namespace wc::search {

// ---------------------------------------------------------------- rules
Rules Rules::make(const std::vector<std::wstring>& folders, const std::vector<std::wstring>& exclude, bool hidden) {
    Rules r; r.hidden = hidden;
    auto expand = [](const std::wstring& s) { wchar_t b[2048]; DWORD n = ExpandEnvironmentStringsW(s.c_str(), b, 2048); return n && n <= 2048 ? std::wstring(b) : s; };
    for (auto& f : folders) { auto p = fullPath(expand(trim(f))); if (!p.empty() && isFolder(p)) r.roots.push_back(p); }
    if (folders.empty())
        for (wchar_t c = L'A'; c <= L'Z'; ++c) { std::wstring d{c, L':', L'\\'}; if (GetDriveTypeW(d.c_str()) == DRIVE_FIXED && isFolder(d)) r.roots.push_back(d); }
    // A folder inside another chosen folder would be listed twice.
    std::ranges::sort(r.roots, {}, &std::wstring::size);
    std::vector<std::wstring> keep;
    for (auto& a : r.roots) if (std::ranges::none_of(keep, [&](auto& b) { return isInside(a, b); })) keep.push_back(a);
    r.roots = keep;
    for (auto& x : exclude) {
        auto e = expand(trim(x));
        if (e.empty()) continue;
        if (e.find_first_of(L"\\/") == std::wstring::npos) { r.excludeNames.insert(lower(e)); continue; }
        // %TEMP% is often a short name such as C:\Users\SOMEON~1; compare with the real one.
        wchar_t b[2048]; DWORD n = GetLongPathNameW(e.c_str(), b, 2048);
        r.excludePaths.push_back(lower(fullPath(n && n < 2048 ? std::wstring(b) : e)));
    }
    return r;
}
bool Rules::skip(std::wstring_view name, DWORD attributes, bool link) const {
    if (link && (attributes & FILE_ATTRIBUTE_DIRECTORY)) return true;   // junctions would list folders twice or loop
    if (!hidden && (attributes & FILE_ATTRIBUTE_HIDDEN)) return true;
    return !excludeNames.empty() && excludeNames.contains(lower(name));
}
bool Rules::skipPath(std::wstring_view p) const { return std::ranges::any_of(excludePaths, [&](auto& x) { return isInside(p, x); }); }
static uint64_t mix(uint64_t h, uint64_t v) { h ^= v; h *= 0x9E3779B97F4A7C15ull; return h ^ (h >> 32); }
static uint64_t hashBytes(uint64_t h, const void* data, size_t n) {
    auto* p = static_cast<const uint8_t*>(data);
    for (; n >= 8; p += 8, n -= 8) { uint64_t v; memcpy(&v, p, 8); h = mix(h, v); }
    uint64_t v = 0; memcpy(&v, p, n); return mix(mix(h, v), n);
}
uint64_t Rules::fingerprint() const {
    uint64_t h = hidden ? 3 : 7;
    auto text = [&](const std::wstring& s) { auto l = lower(s); h = hashBytes(h, l.data(), l.size() * 2); };
    for (auto& r : roots) text(r);
    for (auto& x : excludePaths) text(x);
    std::vector<std::wstring> n(excludeNames.begin(), excludeNames.end()); std::ranges::sort(n);
    for (auto& x : n) text(x);
    return h;
}

// ---------------------------------------------------------------- storage
static const std::array<unsigned char, 256> kLow = [] { std::array<unsigned char, 256> t{}; for (int i = 0; i < 256; ++i) t[(size_t)i] = (unsigned char)(i >= 'A' && i <= 'Z' ? i + 32 : i); return t; }();
static bool ascii(std::string_view s) { return std::ranges::all_of(s, [](char c) { return (unsigned char)c < 128; }); }
static std::string lowUtf8(std::string_view s) {
    if (ascii(s)) { std::string r(s); for (auto& c : r) c = (char)kLow[(unsigned char)c]; return r; }
    return utf8(lower(wide(s)));
}
Index::Index() = default;
uint64_t Index::childKey(uint64_t parent, std::string_view name) { auto l = lowUtf8(name); return hashBytes(parent, l.data(), l.size()); }
uint64_t Index::rootKey(std::wstring_view root) { auto l = lowUtf8(utf8(root)); return hashBytes(0x57434958, l.data(), l.size()); }
uint32_t Index::add(uint32_t parent, uint64_t parentKey, std::string_view name, uint16_t flags, uint64_t size, uint64_t modified) {
    if (names_.size() + name.size() >= UINT32_MAX || e_.size() >= kNone - 1 || name.size() > UINT16_MAX) return kNone;
    if (!ascii(name)) flags |= kFancy;
    uint32_t i = (uint32_t)e_.size();
    e_.push_back({(uint32_t)names_.size(), parent, size, modified, (uint16_t)name.size(), flags, 0});
    names_ += name;
    if (flags & kFolder) folders_[parent == kNone ? parentKey : childKey(parentKey, name)] = i;
    live_.fetch_add(1, std::memory_order_relaxed);
    return i;
}
std::wstring Index::pathOf(uint32_t i) const {
    std::vector<uint32_t> chain;
    for (; i != kNone; i = e_[i].parent) chain.push_back(i);
    std::string s;
    for (size_t k = chain.size(); k-- > 0;) { if (!s.empty() && s.back() != '\\') s += '\\'; s += nameAt(e_[chain[k]]); }
    return wide(s);
}
uint32_t Index::findFolder(const std::wstring& path) const {
    for (uint32_t r = 0; r < e_.size() && (e_[r].flags & kRoot); ++r) {
        auto root = wide(nameAt(e_[r]));
        if (!isInside(path, root)) continue;
        uint64_t key = rootKey(root);
        for (auto& part : split(path.substr(std::min(path.size(), root.size())), L'\\')) key = childKey(key, utf8(part));
        auto it = folders_.find(key);
        return it != folders_.end() && !(e_[it->second].flags & kDead) ? it->second : kNone;
    }
    return kNone;
}
void Index::rebuildFolders() {
    folders_.clear();
    std::vector<uint64_t> key(e_.size());
    for (uint32_t i = 0; i < e_.size(); ++i) {
        auto& e = e_[i];
        if (!(e.flags & kFolder) || (e.flags & kDead)) continue;
        key[i] = e.parent == kNone ? rootKey(wide(nameAt(e))) : childKey(key[e.parent], nameAt(e));
        folders_[key[i]] = i;
    }
}
void Index::spreadDeaths() {
    uint64_t dead = 0;
    for (auto& e : e_) { if (e.parent != kNone && (e_[e.parent].flags & kDead)) e.flags |= kDead; dead += (e.flags & kDead) != 0; }
    dead_ = dead; live_ = e_.size() - dead;
}
void Index::compact() {
    std::vector<uint32_t> to(e_.size(), kNone); std::vector<Entry> keep; std::string names;
    keep.reserve(e_.size() - dead_);
    for (uint32_t i = 0; i < e_.size(); ++i) {
        Entry e = e_[i];
        if (e.flags & kDead) continue;
        auto n = nameAt(e); e.name = (uint32_t)names.size(); names += n;
        if (e.parent != kNone) e.parent = to[e.parent];
        to[i] = (uint32_t)keep.size(); keep.push_back(e);
    }
    e_ = std::move(keep); names_ = std::move(names); dead_ = 0; live_ = e_.size();
    e_.shrink_to_fit(); names_.shrink_to_fit();
    rebuildFolders();
}
uint64_t Index::bytes() const { std::shared_lock l(lock_); return e_.capacity() * sizeof(Entry) + names_.capacity() + folders_.size() * 40; }
void Index::swap(Index& o) {
    std::scoped_lock l(lock_, o.lock_);
    e_.swap(o.e_); names_.swap(o.names_); folders_.swap(o.folders_); std::swap(dead_, o.dead_);
    uint64_t t = live_; live_ = o.live_.load(); o.live_ = t;
}

// ---------------------------------------------------------------- reading folders
void Index::walk(std::vector<std::pair<uint32_t, std::wstring>> start, const Rules& rules, const std::atomic<bool>& stop, bool calm) {
    std::mutex m; std::condition_variable cv; std::deque<std::pair<uint32_t, std::wstring>> queue(start.begin(), start.end()); int busy = 0;
    auto work = [&] {
        if (calm) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
        struct Item { std::string name; uint64_t size, modified; bool folder; };
        std::vector<Item> items;
        std::unique_lock q(m);
        for (;;) {
            cv.wait(q, [&] { return !queue.empty() || !busy || stop; });
            if (stop || queue.empty()) break;
            auto [parent, path] = std::move(queue.back()); queue.pop_back(); ++busy;
            q.unlock();
            items.clear();
            std::vector<std::pair<uint32_t, std::wstring>> sub;
            uint64_t key = 0; bool haveKey = false;
            // Added in batches: a folder with a million files shows results early and never blocks searching for long.
            auto flush = [&] {
                std::unique_lock l(lock_);
                if (!haveKey) {   // the key of this folder, from its ancestors
                    haveKey = true; std::vector<uint32_t> chain; for (uint32_t i = parent; i != kNone; i = e_[i].parent) chain.push_back(i);
                    for (size_t k = chain.size(); k-- > 0;) key = e_[chain[k]].parent == kNone ? rootKey(wide(nameAt(e_[chain[k]]))) : childKey(key, nameAt(e_[chain[k]]));
                }
                for (auto& i : items) {
                    std::wstring full;
                    if (i.folder && rules.skipPath(full = join(path, wide(i.name)))) continue;
                    uint32_t id = add(parent, key, i.name, i.folder ? kFolder : 0, i.size, i.modified);
                    if (i.folder && id != kNone) sub.emplace_back(id, std::move(full));
                }
                items.clear();
            };
            listFolder(path, [&](const DirEntry& d) {
                if (!rules.skip(d.name, d.attributes, d.link())) items.push_back({utf8(d.name), d.size, (uint64_t)d.modified.dwHighDateTime << 32 | d.modified.dwLowDateTime, d.folder()});
                if (items.size() >= 4096) flush();
                return !stop.load(std::memory_order_relaxed);
            });
            flush();
            q.lock(); --busy;
            for (auto& s : sub) queue.push_back(std::move(s));
            cv.notify_all();
        }
        q.unlock(); cv.notify_all();
        if (calm) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    };
    unsigned n = calm || start.size() < 1 ? 1 : std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u);
    std::vector<std::jthread> t;
    for (unsigned i = 0; i < n; ++i) t.emplace_back(work);
}
void Index::scan(const Rules& rules, const std::atomic<bool>& stop, bool calm) {
    std::vector<std::pair<uint32_t, std::wstring>> start;
    {
        std::unique_lock l(lock_);
        e_.clear(); names_.clear(); folders_.clear(); live_ = 0; dead_ = 0;
        for (auto& r : rules.roots) start.emplace_back(add(kNone, rootKey(r), utf8(r), kFolder | kRoot, 0, 0), r);
    }
    walk(std::move(start), rules, stop, calm);
    std::unique_lock l(lock_);
    e_.shrink_to_fit(); names_.shrink_to_fit();
}
void Index::refresh(const std::vector<std::wstring>& paths, const Rules& rules, const std::atomic<bool>& stop) {
    struct Now { uint64_t size, modified; bool folder; };
    std::unordered_map<uint32_t, std::unordered_map<std::string, Now>> now;
    std::vector<uint32_t> ids;
    for (auto& given : paths) {
        auto p = given; uint32_t id = kNone;
        { std::shared_lock l(lock_); id = findFolder(p); }
        if (id == kNone || now.contains(id)) continue;   // below a skipped folder, or new: then its parent changed as well
        std::unordered_map<std::string, Now> list;
        DWORD err = listFolder(p, [&](const DirEntry& d) {
            if (!rules.skip(d.name, d.attributes, d.link()) && !(d.folder() && rules.skipPath(join(p, d.name))))
                list[utf8(d.name)] = {d.size, (uint64_t)d.modified.dwHighDateTime << 32 | d.modified.dwLowDateTime, d.folder()};
            return true;
        });
        if (err && err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) continue;   // busy or no access: keep what we know
        if (err) { if (auto up = parentOf(p); !up.empty() && exists(up)) continue; }         // gone: its parent's refresh removes it
        now[id] = std::move(list);
    }
    if (now.empty()) return;
    std::vector<std::pair<uint32_t, std::wstring>> fresh;
    {
        std::unique_lock l(lock_);
        bool removedFolder = false;
        const uint32_t n = (uint32_t)e_.size();
        for (uint32_t i = 0; i < n; ++i) {
            auto& e = e_[i];
            if (e.parent == kNone || (e.flags & kDead)) continue;
            auto it = now.find(e.parent);
            if (it == now.end()) continue;
            auto f = it->second.find(std::string(nameAt(e)));
            if (f == it->second.end() || f->second.folder != bool(e.flags & kFolder)) {
                e.flags |= kDead; ++dead_; live_.fetch_sub(1, std::memory_order_relaxed); removedFolder |= (e.flags & kFolder) != 0;
            } else { e.size = f->second.size; e.modified = f->second.modified; it->second.erase(f); }
        }
        for (auto& [id, list] : now) {
            if (list.empty()) continue;
            auto base = pathOf(id); uint64_t key = 0;
            for (auto& [k, v] : folders_) if (v == id) { key = k; break; }
            for (auto& [name, v] : list) {
                uint32_t c = add(id, key, name, v.folder ? kFolder : 0, v.size, v.modified);
                if (v.folder && c != kNone) fresh.emplace_back(c, join(base, wide(name)));
            }
        }
        if (removedFolder) spreadDeaths();
    }
    if (!fresh.empty()) walk(std::move(fresh), rules, stop, true);
    std::unique_lock l(lock_);
    if (dead_ > 10000 && dead_ > e_.size() / 8) compact();
}

// ---------------------------------------------------------------- searching
static size_t findLow(std::string_view hay, std::string_view needle) {   // needle is lower case
    if (needle.size() > hay.size()) return std::string_view::npos;
    const unsigned char f = (unsigned char)needle[0];
    for (size_t i = 0, end = hay.size() - needle.size(); i <= end; ++i) {
        if (kLow[(unsigned char)hay[i]] != f) continue;
        size_t k = 1;
        while (k < needle.size() && kLow[(unsigned char)hay[i + k]] == (unsigned char)needle[k]) ++k;
        if (k == needle.size()) return i;
    }
    return std::string_view::npos;
}
bool Index::matches(const Query& q, const Entry& e, uint32_t id, uint32_t inFolder, int& score) const {
    if (e.flags & (kDead | kRoot)) return false;
    const bool folder = e.flags & kFolder;
    if ((q.foldersOnly && !folder) || (q.filesOnly && folder)) return false;
    if (e.size < q.minSize || e.size > q.maxSize || e.modified < q.after || e.modified >= q.before) return false;
    std::string_view name = nameAt(e);
    std::string folded;   // only names with letters beyond ASCII need the slow lower-case conversion
    if (e.flags & kFancy) { folded = lowUtf8(name); name = folded; }
    if (!q.extensions.empty()) {
        size_t dot = name.rfind('.');
        if (dot == std::string_view::npos) return false;
        auto x = name.substr(dot + 1);
        if (std::ranges::none_of(q.extensions, [&](auto& w) { return w.size() == x.size() && findLow(x, w) == 0; })) return false;
    }
    score = 0;
    std::string path;
    for (auto& t : q.terms) {
        std::string_view where = name;
        if (t.path) { if (path.empty()) path = lowUtf8(utf8(pathOf(id))); where = path; }
        size_t at;
        if (t.wildcard) { at = wildcard(t.text, t.path || (e.flags & kFancy) ? std::string(where) : lowUtf8(where)) ? 0 : std::string_view::npos; }
        else at = findLow(where, t.text);
        if ((at != std::string_view::npos) == t.negate) return false;
        if (t.negate || t.path) continue;
        size_t stem = name.rfind('.'); if (stem == std::string_view::npos || stem == 0) stem = name.size();
        if (at == 0 && (t.text.size() == name.size() || t.text.size() == stem)) score += 1000;
        else if (at == 0) score += 600;
        else if (!isalnum((unsigned char)where[at - 1])) score += 400;
        else score += 200;
    }
    if (inFolder != kNone) { uint32_t p = e.parent; while (p != kNone && p != inFolder) p = e_[p].parent; if (p == kNone) return false; }
    int depth = 0; for (uint32_t p = e.parent; p != kNone; p = e_[p].parent) ++depth;
    score += (folder ? 20 : 0) - std::min<int>((int)name.size(), 100) - depth * 4;
    return true;
}
Found Index::find(const Query& q, size_t max, const std::function<bool()>& cancelled) const {
    Found out;
    std::shared_lock l(lock_);
    uint32_t in = kNone;
    if (!q.folder.empty()) { in = findFolder(fullPath(q.folder)); if (in == kNone) return out; }
    struct Pick { int score; uint32_t id; bool operator<(const Pick& o) const { return score != o.score ? score > o.score : id < o.id; } };
    const uint32_t n = (uint32_t)e_.size(), block = 16384;
    std::atomic<uint32_t> next = 0; std::atomic<uint64_t> total = 0; std::atomic<bool> stopped = false;
    std::mutex m; std::vector<Pick> all;
    auto work = [&] {
        std::vector<Pick> heap; uint64_t mine = 0;   // the worst kept result sits at the front
        for (uint32_t b; !stopped && (b = next.fetch_add(block)) < n;) {
            if (cancelled && cancelled()) { stopped = true; break; }
            for (uint32_t i = b, end = std::min(n, b + block); i < end; ++i) {
                int s;
                if (!matches(q, e_[i], i, in, s)) continue;
                ++mine; Pick p{s, i};
                if (heap.size() < max) { heap.push_back(p); std::push_heap(heap.begin(), heap.end()); }
                else if (max && p < heap.front()) { std::pop_heap(heap.begin(), heap.end()); heap.back() = p; std::push_heap(heap.begin(), heap.end()); }
            }
        }
        total += mine;
        std::scoped_lock g(m); all.insert(all.end(), heap.begin(), heap.end());
    };
    unsigned threads = n < 100000 ? 1 : std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    { std::vector<std::jthread> t; for (unsigned i = 1; i < threads; ++i) t.emplace_back(work); work(); }
    out.stopped = stopped; out.total = total;
    std::sort(all.begin(), all.end());
    if (all.size() > max) all.resize(max);
    for (auto& p : all) { auto& e = e_[p.id]; out.hits.push_back({pathOf(p.id), bool(e.flags & kFolder), e.size, e.modified, p.score}); }
    return out;
}

// ---------------------------------------------------------------- saving
namespace { struct Header { char magic[8]; uint64_t fingerprint, entries, names, dead, check; }; constexpr char kMagic[8] = {'W', 'C', 'I', 'N', 'D', 'E', 'X', '2'}; }
Status Index::save(const std::wstring& file, uint64_t fingerprint) const {
    std::shared_lock l(lock_);
    Header h{}; memcpy(h.magic, kMagic, 8); h.fingerprint = fingerprint; h.entries = e_.size(); h.names = names_.size(); h.dead = dead_;
    h.check = hashBytes(hashBytes(h.entries ^ h.names, e_.data(), e_.size() * sizeof(Entry)), names_.data(), names_.size());
    auto raw = [](const void* p, size_t n) { return std::string_view(static_cast<const char*>(p), n); };
    return writeFileAtomic(file, {raw(&h, sizeof h), raw(e_.data(), e_.size() * sizeof(Entry)), names_}, false);   // searching goes on meanwhile
}
Status Index::load(const std::wstring& file, uint64_t fingerprint) {
    auto t = readFile(file, 8ull << 30);
    if (!t) return std::unexpected(t.error());
    Header h;
    if (t->size() < sizeof h) return failWith(L"The saved index is too short");
    memcpy(&h, t->data(), sizeof h);
    if (memcmp(h.magic, kMagic, 8)) return failWith(L"The saved index is from another version");
    if (h.fingerprint != fingerprint) return failWith(L"The indexed folders have changed");
    if (h.entries >= kNone || h.names >= UINT32_MAX || t->size() != sizeof h + h.entries * sizeof(Entry) + h.names) return failWith(L"The saved index is damaged");
    std::vector<Entry> e((size_t)h.entries);
    memcpy(e.data(), t->data() + sizeof h, e.size() * sizeof(Entry));
    std::string names(t->data() + sizeof h + e.size() * sizeof(Entry), (size_t)h.names);
    if (hashBytes(hashBytes(h.entries ^ h.names, e.data(), e.size() * sizeof(Entry)), names.data(), names.size()) != h.check) return failWith(L"The saved index is damaged");
    for (uint32_t i = 0; i < e.size(); ++i)   // nothing read from disk may point outside the data
        if ((uint64_t)e[i].name + e[i].length > names.size() || (e[i].parent == kNone ? !(e[i].flags & kRoot) : e[i].parent >= i)) return failWith(L"The saved index is damaged");
    std::unique_lock l(lock_);
    e_ = std::move(e); names_ = std::move(names); dead_ = h.dead; live_ = e_.size() - std::min<uint64_t>(dead_, e_.size());
    rebuildFolders();
    return {};
}
}
