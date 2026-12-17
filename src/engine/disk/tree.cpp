#include "tree.h"
#include "core/fs.h"
#include "core/system.h"
#include "core/text.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <map>
#include <thread>
#include <unordered_map>
namespace wc::disk {
uint32_t Tree::add(uint32_t parent, std::string_view name, uint64_t size, uint64_t used, uint16_t flags) {
    if (n_.size() >= UINT32_MAX - 1 || names_.size() + name.size() > UINT32_MAX) return kNone;
    Node n; n.size = size; n.used = used; n.parent = parent; n.flags = flags; n.name = (uint32_t)names_.size(); n.length = (uint16_t)std::min<size_t>(name.size(), UINT16_MAX);
    names_ += name; uint32_t id = (uint32_t)n_.size();
    if (parent != kNone) { n.next = n_[parent].first; n_[parent].first = id; }
    n_.push_back(n); return id;
}
Status Tree::scan(const std::wstring& root, const std::atomic<bool>& stop, Progress& progress) {
    n_.clear(); names_.clear(); denied_ = 0; root_ = fullPath(root);
    if (DWORD e = listFolder(root_, [](const DirEntry&) { return false; })) return fail(L"This folder cannot be read", e);
    add(kNone, utf8(root_), 0, 0, 1);
    std::mutex m; std::condition_variable cv; std::deque<std::pair<uint32_t, std::wstring>> queue{{0, root_}}; int busy = 0;
    auto work = [&] {
        struct Item { std::string name; uint64_t size, used; uint16_t flags; };
        std::vector<Item> items; std::vector<std::pair<uint32_t, std::wstring>> sub;
        std::unique_lock q(m);
        for (;;) {
            cv.wait(q, [&] { return !queue.empty() || !busy || stop; });
            if (stop || queue.empty()) break;
            auto [parent, path] = std::move(queue.back()); queue.pop_back(); ++busy; q.unlock();
            items.clear(); sub.clear(); uint64_t used = 0;
            DWORD e = listFolder(path, [&](const DirEntry& d) {
                uint16_t f = (uint16_t)((d.folder() ? 1 : 0) | (d.link() ? 2 : 0) | (!d.folder() && d.onlineOnly() ? 4 : 0));
                items.push_back({utf8(d.name), d.size, d.allocated, f}); used += d.allocated;
                return !stop.load(std::memory_order_relaxed);
            });
            progress.files += items.size(); progress.used += used;
            q.lock();
            if (e) { n_[parent].flags |= 8; ++denied_; }
            for (auto& i : items) { uint32_t id = add(parent, i.name, i.size, i.used, i.flags); if (id != kNone && (i.flags & 3) == 1) sub.emplace_back(id, join(path, wide(i.name))); }
            --busy; for (auto& s : sub) queue.push_back(std::move(s));
            cv.notify_all();
        }
        q.unlock(); cv.notify_all();
    };
    { std::vector<std::jthread> t; for (unsigned i = 0, n = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u); i < n; ++i) t.emplace_back(work); }
    for (uint32_t i = size(); i-- > 1;) {   // children always come after their folder, so one backward pass adds everything up
        auto& c = n_[i]; auto& p = n_[c.parent]; p.size += c.size; p.used += c.used; p.files += c.folder() ? c.files : 1;
    }
    return {};
}
std::wstring Tree::name(uint32_t i) const { return i ? wide({names_.data() + n_[i].name, n_[i].length}) : root_; }
std::wstring Tree::path(uint32_t i) const {
    std::vector<uint32_t> c; for (; i && i != kNone; i = n_[i].parent) c.push_back(i);
    auto p = root_; for (size_t k = c.size(); k-- > 0;) p = join(p, name(c[k]));
    return p;
}
std::vector<uint32_t> Tree::children(uint32_t i) const {
    std::vector<uint32_t> v; for (uint32_t c = n_[i].first; c != kNone; c = n_[c].next) if (!n_[c].gone()) v.push_back(c);
    std::sort(v.begin(), v.end(), [&](uint32_t a, uint32_t b) { return n_[a].used != n_[b].used ? n_[a].used > n_[b].used : a < b; });
    return v;
}
std::vector<uint32_t> Tree::largest(size_t max) const {
    auto more = [&](uint32_t a, uint32_t b) { return n_[a].used != n_[b].used ? n_[a].used > n_[b].used : a < b; };
    std::vector<uint32_t> h;
    for (uint32_t i = 1; i < size(); ++i) {
        auto& n = n_[i]; if (n.folder() || n.gone() || !n.used) continue;
        if (h.size() == max && !more(i, h.front())) continue;
        h.push_back(i); std::push_heap(h.begin(), h.end(), more);
        if (h.size() > max) { std::pop_heap(h.begin(), h.end(), more); h.pop_back(); }
    }
    std::sort_heap(h.begin(), h.end(), more);
    return h;
}
std::vector<TypeUse> Tree::types(uint32_t under, size_t max) const {
    std::unordered_map<std::string, TypeUse> m; std::vector<bool> in(n_.size()); in[under] = true;
    for (uint32_t i = under + 1; i < size(); ++i) {
        auto& n = n_[i]; if (n.gone() || !in[n.parent]) continue;
        in[i] = true; if (n.folder()) continue;
        std::string_view s(names_.data() + n.name, n.length); size_t dot = s.rfind('.');
        std::string e(dot == s.npos || dot == 0 || s.size() - dot > 12 ? "" : s.substr(dot + 1)); for (auto& c : e) if (c >= 'A' && c <= 'Z') c += 32;
        auto& t = m[e]; t.used += n.used; ++t.files;
    }
    std::vector<TypeUse> v; for (auto& [k, t] : m) { t.type = k.empty() ? L"(no type)" : L"." + wide(k); v.push_back(std::move(t)); }
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.used != b.used ? a.used > b.used : a.type < b.type; });
    if (v.size() > max) { TypeUse o{L"(all other types)"}; for (size_t i = max - 1; i < v.size(); ++i) { o.used += v[i].used; o.files += v[i].files; } v.resize(max - 1); v.push_back(std::move(o)); }
    return v;
}
void Tree::remove(uint32_t i) {
    if (!i || i >= size() || n_[i].gone()) return;
    uint64_t s = n_[i].size, u = n_[i].used; uint32_t f = n_[i].folder() ? n_[i].files : 1;
    for (uint32_t p = n_[i].parent; p != kNone; p = n_[p].parent) { n_[p].size -= s; n_[p].used -= u; n_[p].files -= f; }
    n_[i].flags |= 16;
    if (n_[i].folder()) for (uint32_t k = i + 1; k < size(); ++k) if (!n_[k].gone() && n_[n_[k].parent].gone()) n_[k].flags |= 16;
}
uint32_t Tree::find(const std::wstring& p) const {
    if (n_.empty() || !isInside(p, root_)) return kNone;
    if (iequals(p, root_)) return 0;
    uint32_t at = 0;
    for (auto& part : split(std::wstring_view(p).substr(root_.size()), L'\\')) {
        uint32_t c = n_[at].first; while (c != kNone && (n_[c].gone() || !iequals(name(c), part))) c = n_[c].next;
        if (c == kNone) return kNone;
        at = c;
    }
    return at;
}

// ---------------------------------------------------------------- duplicates
static Handle openRead(const std::wstring& p) { return Handle(CreateFileW(longPath(p).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)); }
template <class F> static void parallel(size_t count, const std::atomic<bool>& stop, F f) {
    std::atomic<size_t> next{0}; std::vector<std::jthread> t;
    for (unsigned i = 0, n = std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u); i < n; ++i) t.emplace_back([&] { for (size_t k; !stop && (k = next++) < count;) f(k); });
}
std::vector<DuplicateGroup> findDuplicates(const Tree& t, uint64_t minSize, const std::atomic<bool>& stop, DuplicateProgress& progress) {
    std::unordered_map<uint64_t, std::vector<uint32_t>> bySize;
    for (uint32_t i = 1; i < t.size(); ++i) { auto& n = t.at(i); if (!n.folder() && !n.gone() && !n.online() && !n.link() && n.size >= std::max<uint64_t>(minSize, 1)) bySize[n.size].push_back(i); }
    struct Candidate { uint32_t id; uint64_t size; std::string head, whole; FILE_ID_INFO file{}; };
    std::vector<Candidate> c;
    for (auto& [s, v] : bySize) if (v.size() > 1) for (auto i : v) c.push_back({i, s});
    constexpr DWORD kHead = 64 * 1024;
    progress.total = c.size() * (uint64_t)kHead;
    parallel(c.size(), stop, [&](size_t k) {
        auto& x = c[k]; progress.bytes += kHead;
        auto h = openRead(t.path(x.id)); std::string b(kHead, 0); DWORD n = 0; LARGE_INTEGER now;
        // A file that changed since the scan is not compared: its size in the tree is no longer true.
        if (!h || !GetFileSizeEx(h.get(), &now) || (uint64_t)now.QuadPart != x.size || !GetFileInformationByHandleEx(h.get(), FileIdInfo, &x.file, sizeof x.file) || !ReadFile(h.get(), b.data(), kHead, &n, nullptr)) return;
        b.resize(n); x.head = sha256(b); if (x.size <= n) x.whole = x.head;
    });
    std::map<std::pair<uint64_t, std::string>, std::vector<size_t>> byHead;
    for (size_t k = 0; k < c.size(); ++k) if (!c[k].head.empty()) byHead[{c[k].size, c[k].head}].push_back(k);
    std::vector<size_t> full;
    for (auto& [key, v] : byHead) {
        std::vector<size_t> own;   // one name per real file
        for (auto k : v) if (std::none_of(own.begin(), own.end(), [&](size_t o) { return !memcmp(&c[o].file, &c[k].file, sizeof(FILE_ID_INFO)); })) own.push_back(k);
        v = own; if (v.size() > 1) for (auto k : v) if (c[k].whole.empty()) { full.push_back(k); progress.total += c[k].size; }
    }
    parallel(full.size(), stop, [&](size_t i) {
        auto& x = c[full[i]]; uint64_t done = 0;
        auto r = sha256File(t.path(x.id), [&](uint64_t at) { progress.bytes += at - done; done = at; return !stop; });
        if (r) x.whole = *r;
    });
    std::vector<DuplicateGroup> out;
    if (stop) return out;
    for (auto& [key, v] : byHead) {
        std::map<std::string, DuplicateGroup> g;
        for (auto k : v) if (!c[k].whole.empty()) { auto& d = g[c[k].whole]; d.size = key.first; d.files.push_back(c[k].id); }
        for (auto& [h, d] : g) if (d.files.size() > 1) { std::sort(d.files.begin(), d.files.end()); out.push_back(std::move(d)); }
    }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.wasted() != b.wasted() ? a.wasted() > b.wasted() : a.files[0] < b.files[0]; });
    return out;
}

// ---------------------------------------------------------------- treemap
std::vector<Tile> treemap(const std::vector<double>& s, Tile a) {
    std::vector<Tile> out(s.size(), Tile{a.x, a.y, 0, 0});
    double total = 0; for (double v : s) total += std::max(v, 0.);
    if (total <= 0 || a.w <= 0 || a.h <= 0) return out;
    double k = (double)a.w * a.h / total, x = a.x, y = a.y, w = a.w, h = a.h;
    for (size_t i = 0; i < s.size();) {
        double side = std::min(w, h), sum = 0, best = 1e300; size_t j = i;
        if (side <= 1e-9 || s[i] <= 0) break;
        for (; j < s.size() && s[j] > 0; ++j) {   // take more tiles into this row while their shape improves
            double n = sum + s[j] * k, worst = std::max(side * side * s[i] * k / (n * n), n * n / (side * side * s[j] * k));
            if (worst > best) break;
            best = worst; sum = n;
        }
        double depth = sum / side, at = 0;
        for (size_t q = i; q < j; ++q) {
            double len = s[q] * k / depth;
            out[q] = w >= h ? Tile{(float)x, (float)(y + at), (float)depth, (float)len} : Tile{(float)(x + at), (float)y, (float)len, (float)depth};
            at += len;
        }
        if (w >= h) { x += depth; w -= depth; } else { y += depth; h -= depth; }
        i = j;
    }
    return out;
}
}
