// Disk Space: a map of what fills a drive, the largest files, file types and exact duplicates.
//   wincore-disk [folder] [--tab 0..3] [--pin]
// Nothing is ever deleted by itself. Deleting always means: you select, you confirm, it goes to the Recycle Bin.
#include "core/fs.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/disk/tree.h"
#include "engine/files/shell.h"
#include "ui/icons.h"
#include <windowsx.h>
#include <shlobj.h>
#include <algorithm>
#include <map>
#include <thread>
using namespace wc;
using ui::Rect;

class DiskWindow : public ui::Window {
    enum Id { Pick = 1, Again, Up, TabMap, TabLarge, TabTypes, TabSame, Children, Files, Types, Show, Delete, FindSame, PickSame };
    struct SameRow { uint32_t group = 0, node = disk::kNone; };   // no node: the heading of a group
    struct Block { uint32_t node; Rect r; int depth; bool open; uint64_t rest = 0; };
    std::shared_ptr<disk::Tree> tree_; disk::Tree::Progress progress_; std::atomic<bool> stop_{false}; std::jthread worker_;
    disk::DuplicateProgress sameProgress_; std::vector<disk::DuplicateGroup> same_; std::vector<SameRow> sameRows_; bool sameDone_ = false;
    enum { Idle, Scanning, Comparing } state_ = Idle; std::wstring root_, problem_; ULONGLONG took_ = 0;
    uint32_t here_ = 0, hover_ = disk::kNone; int tab_ = 0; std::vector<uint32_t> kids_, large_; std::vector<disk::TypeUse> types_; std::vector<Block> blocks_;
    std::map<uint32_t, std::pair<std::vector<uint32_t>, uint64_t>> top_;   // biggest items per drawn folder, and the size of all the others
    HWND pick_{}, again_{}, up_{}, tabs_[4]{}, list_{}, files_{}, typeList_{}, show_{}, del_{}, findSame_{}, pickSame_{}; std::unique_ptr<ui::Icons> icons_; bool pin_;
public:
    DiskWindow(std::wstring root, int tab, bool pin) : root_(std::move(root)), tab_(tab), pin_(pin) {}
    ~DiskWindow() override { stop_ = true; if (worker_.joinable()) worker_.join(); }
    bool open() {
        if (!create(L"Disk Space", WS_OVERLAPPEDWINDOW, 0, 1080, 680)) return false;
        icons_ = std::make_unique<ui::Icons>(dispatcher(), [this] { InvalidateRect(list_, nullptr, FALSE); InvalidateRect(files_, nullptr, FALSE); });
        pick_ = button(Pick, L"Choose a drive or folder", ui::Button::Accent, 0xEDA2); again_ = button(Again, L"Scan again"); up_ = button(Up, L"Up one folder", ui::Button::Flat, 0xE74A);
        const wchar_t* names[] = {L"Map", L"Largest files", L"File types", L"Duplicates"};
        for (int i = 0; i < 4; ++i) tabs_[i] = button(TabMap + i, names[i], ui::Button::Tab);
        check(tabs_[tab_], true);
        list_ = list(Children, LVS_SINGLESEL | LVS_SHAREIMAGELISTS, {{L"Name", 190.f}, {L"Size", -84.f}, {L"Share", -58.f}});
        files_ = list(Files, LVS_SHAREIMAGELISTS, {{L"Name", 300.f}, {L"Size", -90.f}, {L"Folder", 560.f}});
        typeList_ = list(Types, LVS_SINGLESEL, {{L"Type", 160.f}, {L"Size", -100.f}, {L"Files", -100.f}, {L"Share", -80.f}});
        for (HWND l : {list_, files_}) ListView_SetImageList(l, ui::Icons::systemImages(false), LVSIL_SMALL);
        show_ = button(Show, L"Show in folder"); del_ = button(Delete, L"Move to Recycle Bin…", ui::Button::Danger);
        findSame_ = button(FindSame, L"Find duplicates (1 MB and larger)", ui::Button::Accent); pickSame_ = button(PickSame, L"Select extra copies");
        applyLook(); refresh(); layout(); appear(pin_);
        if (!root_.empty()) scan(root_);
        return true;
    }
private:
    void scan(const std::wstring& root) {
        stop_ = true; if (worker_.joinable()) worker_.join();
        stop_ = false; root_ = root; tree_.reset(); same_.clear(); sameRows_.clear(); sameDone_ = false; kids_.clear(); large_.clear(); types_.clear(); blocks_.clear(); top_.clear(); problem_.clear();
        progress_.files = 0; progress_.used = 0; state_ = Scanning; here_ = 0; took_ = GetTickCount64(); SetTimer(h_, 1, 200, nullptr); refresh();
        worker_ = std::jthread([this, root, d = dispatcher()] {
            auto t = std::make_shared<disk::Tree>(); auto r = t->scan(root, stop_, progress_);
            auto large = r ? t->largest(1000) : std::vector<uint32_t>{}; auto types = r ? t->types(0, 200) : std::vector<disk::TypeUse>{};
            d->post([this, t, r, large = std::move(large), types = std::move(types), stopped = stop_.load()]() mutable {
                KillTimer(h_, 1); state_ = Idle; took_ = GetTickCount64() - took_;
                if (!r) problem_ = r.error().text(); else if (stopped) problem_ = L"Stopped"; else { tree_ = std::move(t); large_ = std::move(large); types_ = std::move(types); logInfo(L"Measured {} items in {} ms", tree_->size(), took_); }
                refresh();
            });
        });
    }
    void compare() {
        if (!tree_ || state_ != Idle) return;
        if (worker_.joinable()) worker_.join();
        stop_ = false; sameProgress_.bytes = 0; sameProgress_.total = 0; state_ = Comparing; SetTimer(h_, 1, 200, nullptr); refresh();
        worker_ = std::jthread([this, t = tree_, d = dispatcher()] {
            auto g = disk::findDuplicates(*t, 1 << 20, stop_, sameProgress_);
            d->post([this, g = std::move(g), stopped = stop_.load()]() mutable { KillTimer(h_, 1); state_ = Idle; sameDone_ = !stopped; same_ = std::move(g); sameTable(); refresh(); });
        });
    }
    void sameTable() { sameRows_.clear(); for (uint32_t i = 0; i < same_.size(); ++i) { sameRows_.push_back({i}); for (auto n : same_[i].files) sameRows_.push_back({i, n}); } }
    void go(uint32_t node) { if (!tree_ || !tree_->at(node).folder() || tree_->at(node).link()) return; here_ = node; hover_ = disk::kNone; refresh(); }

    // Puts everything on screen in step with the state.
    void refresh() {
        bool ready = tree_ && state_ != Scanning;
        if (ready) kids_ = tree_->children(here_); else kids_.clear();
        ui::setRows(list_, (int)kids_.size(), false); ui::setRows(files_, tab_ == 3 ? (int)sameRows_.size() : (int)large_.size(), false); ui::setRows(typeList_, (int)types_.size(), false);
        ui::setText(again_, state_ == Idle ? L"Scan again" : L"Stop"); EnableWindow(again_, state_ != Idle || !root_.empty()); EnableWindow(up_, ready && here_);
        show(list_, tab_ == 0 && ready); show(files_, (tab_ == 1 && ready) || (tab_ == 3 && !sameRows_.empty() && state_ == Idle)); show(typeList_, tab_ == 2 && ready);
        show(findSame_, tab_ == 3 && ready && !sameDone_ && state_ == Idle); show(pickSame_, tab_ == 3 && !sameRows_.empty() && state_ == Idle);
        show(show_, tab_ != 2); show(del_, tab_ != 2); buttons(); arrange(); repaint();
    }
    std::vector<uint32_t> chosen() const {
        std::vector<uint32_t> v; if (!tree_ || state_ != Idle) return v;
        if (tab_ == 0) for (int i : ui::selectedRows(list_)) v.push_back(kids_[(size_t)i]);
        if (tab_ == 1) for (int i : ui::selectedRows(files_)) v.push_back(large_[(size_t)i]);
        if (tab_ == 3) for (int i : ui::selectedRows(files_)) if (sameRows_[(size_t)i].node != disk::kNone) v.push_back(sameRows_[(size_t)i].node);
        return v;
    }
    void buttons() { auto c = chosen(); EnableWindow(show_, c.size() == 1); EnableWindow(del_, !c.empty()); }
    void showInFolder() {
        auto c = chosen(); if (c.size() != 1) return;
        auto p = tree_->path(c[0]), files = join(exeFolder(), L"wincore-files.exe"); Status s;
        if (exists(files)) { if (auto r = runProgram(files, {L"--select", p}); !r) s = std::unexpected(r.error()); } else s = openWithShell(join(knownFolder(FOLDERID_Windows), L"explorer.exe"), L"/select," + quoteArg(p));
        if (!s) ui::tell(h_, L"Could not show the folder", s.error().text(), true);
    }
    void remove() {
        auto c = chosen(); if (c.empty()) return;
        std::vector<std::wstring> paths; uint64_t bytes = 0;
        for (auto i : c) { paths.push_back(tree_->path(i)); bytes += tree_->at(i).used; }
        if (auto ok = files::mayRemove(paths); !ok) { ui::tell(h_, L"This cannot be deleted here", ok.error().text(), true); return; }
        if (tab_ == 3) for (auto& g : same_) {
            size_t picked = 0; for (auto f : g.files) if (std::ranges::find(c, f) != c.end()) ++picked;
            if (picked == g.files.size()) { ui::tell(h_, L"Every copy of a file is selected", L"Leave at least one copy of \"" + tree_->name(g.files[0]) + L"\" unselected, so the file is not lost.", true); return; }
        }
        auto what = c.size() == 1 ? L"\"" + tree_->name(c[0]) + L"\"" : formatCount(c.size()) + L" items";
        if (ui::question(h_, L"Move " + what + L" to the Recycle Bin?", std::format(L"{}\n\nThis takes {}. The space is free again after you empty the Recycle Bin, and until then you can restore everything from there.", paths[0] + (paths.size() > 1 ? std::format(L"\nand {} more", paths.size() - 1) : L""), formatBytes(bytes)), L"Move to Recycle Bin", {}, true) != ui::Answer::First) return;
        auto r = files::recycle(h_, paths);
        if (r) for (auto& p : r->done) { auto i = tree_->find(p); if (i != disk::kNone) tree_->remove(i); }
        else ui::tell(h_, L"Not everything was moved", r.error().text(), true);
        std::erase_if(large_, [&](uint32_t i) { return tree_->at(i).gone(); }); types_ = tree_->types(0, 200); top_.clear();
        for (auto& g : same_) std::erase_if(g.files, [&](uint32_t i) { return tree_->at(i).gone(); });
        std::erase_if(same_, [](auto& g) { return g.files.size() < 2; }); sameTable(); refresh();
    }
    void selectExtras() {   // keeps the newest copy in every group
        ListView_SetItemState(files_, -1, 0, LVIS_SELECTED);
        auto age = [&](uint32_t n) { WIN32_FILE_ATTRIBUTE_DATA a{}; GetFileAttributesExW(longPath(tree_->path(n)).c_str(), GetFileExInfoStandard, &a); return (uint64_t)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime; };
        for (size_t i = 0; i < sameRows_.size();) {
            size_t e = i + 1, keep = e; uint64_t best = 0;
            for (; e < sameRows_.size() && sameRows_[e].node != disk::kNone; ++e) if (auto t = age(sameRows_[e].node); t > best) { best = t; keep = e; }
            for (size_t k = i + 1; k < e; ++k) if (k != keep) ListView_SetItemState(files_, (int)k, LVIS_SELECTED, LVIS_SELECTED);
            i = e;
        }
        SetFocus(files_); buttons(); repaint();
    }
    void chooseRoot() {
        std::vector<std::pair<int, std::wstring>> items; std::vector<std::wstring> roots; wchar_t d[256]{}; GetLogicalDriveStringsW(255, d);
        for (const wchar_t* p = d; *p; p += wcslen(p) + 1) {
            UINT t = GetDriveTypeW(p); ULARGE_INTEGER freeB{}, total{}; if ((t != DRIVE_FIXED && t != DRIVE_REMOVABLE && t != DRIVE_REMOTE) || !GetDiskFreeSpaceExW(p, nullptr, &total, &freeB)) continue;
            wchar_t label[64]{}; GetVolumeInformationW(p, label, 64, nullptr, nullptr, nullptr, nullptr, 0);
            roots.push_back(p); items.emplace_back((int)roots.size(), std::format(L"{}  {}   {} free of {}", p, label, formatBytes(freeB.QuadPart), formatBytes(total.QuadPart)));
        }
        items.emplace_back(0, L""); items.emplace_back(100, L"Choose a folder…");
        RECT r; GetWindowRect(pick_, &r); int c = ui::menu(h_, {r.left, r.bottom}, items);
        if (c == 100) { if (auto f = ui::pickFolder(h_, L"Choose a folder to measure")) scan(*f); } else if (c > 0) scan(roots[(size_t)c - 1]);
    }

    Rect mapArea() const { auto c = client(); return {400, 100, c.w - 416, c.h - 188}; }
    void layout() override {
        if (!del_) return;
        auto c = client(); place(pick_, {16, 12, 214, 32}); place(again_, {238, 12, 100, 32}); place(up_, {346, 12, 32, 32});
        float x = 16; for (int i = 0; i < 4; ++i) { place(tabs_[i], {x, 54, 120, 32}); x += 124; }
        float h = c.h - 188; place(list_, {16, 100, 368, h}); place(files_, {16, 100, c.w - 32, h}); place(typeList_, {16, 100, 480, h});
        place(del_, {c.w - 196, c.h - 76, 180, 32}); place(show_, {c.w - 330, c.h - 76, 126, 32}); place(findSame_, {c.w / 2 - 140, 190, 280, 36}); place(pickSame_, {16, c.h - 76, 170, 32});
        arrange();
    }
    const std::pair<std::vector<uint32_t>, uint64_t>& top(uint32_t n) {
        auto [it, fresh] = top_.try_emplace(n);
        if (fresh) { auto v = tree_->children(n); for (size_t i = 300; i < v.size(); ++i) it->second.second += tree_->at(v[i]).used; if (v.size() > 300) v.resize(300); it->second.first = std::move(v); }
        return it->second;
    }
    void arrange() { blocks_.clear(); if (tree_ && tab_ == 0 && state_ != Scanning) { auto a = mapArea(); if (a.w > 20 && a.h > 20) arrange(here_, a, 0); } }
    void arrange(uint32_t node, const Rect& a, int depth) {
        auto& [ids, rest] = top(node); std::vector<std::pair<uint32_t, uint64_t>> v; for (auto i : ids) if (tree_->at(i).used) v.emplace_back(i, tree_->at(i).used);
        if (rest) { auto at = std::ranges::find_if(v, [&](auto& p) { return p.second < rest; }); v.insert(at, {disk::kNone, rest}); }
        std::vector<double> s; for (auto& p : v) s.push_back((double)p.second);
        auto t = disk::treemap(s, {a.x, a.y, a.w, a.h});
        for (size_t i = 0; i < t.size(); ++i) {
            Rect r{t[i].x, t[i].y, t[i].w, t[i].h}; if (r.w < 3 || r.h < 3) continue;
            r = r.inset(1, 1);   // a gap between tiles keeps them apart without relying on colour
            bool folder = v[i].first != disk::kNone && tree_->at(v[i].first).folder(), open = folder && depth < 3 && r.w > 70 && r.h > 52;
            blocks_.push_back({v[i].first, r, depth, open, v[i].second});
            if (open) arrange(v[i].first, {r.x + 3, r.y + 21, r.w - 6, r.h - 24}, depth + 1);
        }
    }
    const Block* blockAt(int px_, int py_) const { float x = dip(px_), y = dip(py_); for (size_t i = blocks_.size(); i-- > 0;) if (blocks_[i].r.contains(x, y)) return &blocks_[i]; return nullptr; }
    void paint(ui::Canvas& c) override {
        auto& p = colors(); ui::Font f; f.size = 13; auto w = c.width(), h = c.height();
        std::wstring where = tree_ && state_ != Scanning ? tree_->path(here_) : root_;
        if (!where.empty()) { ui::Font b = f; b.weight = 600; c.text(where, {388, 12, w - 404, 32}, b, p.text); }
        c.line(0, 92, w, 92, p.border); c.line(0, h - 40, w, h - 40, p.border);
        std::wstring status, middle;
        if (state_ == Scanning) middle = std::format(L"Measuring…\n{} items, {} so far", formatCount(progress_.files), formatBytes(progress_.used));
        else if (!tree_) middle = !problem_.empty() ? problem_ : L"Choose a drive or folder to see what takes up its space.\nNothing is changed, and nothing is deleted without your say.";
        else if (tab_ == 3) {
            if (state_ == Comparing) { uint64_t t = sameProgress_.total; middle = std::format(L"Comparing file contents…  {} of {}", formatBytes(std::min<uint64_t>(sameProgress_.bytes, t)), formatBytes(t)); }
            else if (!sameDone_) middle = L"Compares the contents of files with the same size. This reads from the disk and can take some minutes.";
            else if (same_.empty()) middle = L"No duplicates of 1 MB or larger were found.";
        }
        if (!middle.empty()) { ui::Font m; m.size = 15; m.align = ui::Align::Center; m.wrap = true; m.top = true; c.text(middle, {w / 2 - 300, 130, 600, 60}, m, p.dim); }
        if (tab_ == 0) for (auto& b : blocks_) tile(c, b);
        if (tree_ && state_ != Scanning) {
            auto& n = tree_->at(0); ULARGE_INTEGER total{}, freeB{}; bool drive = parentOf(root_).empty() && GetDiskFreeSpaceExW(root_.c_str(), nullptr, &total, &freeB);
            status = std::format(L"{} in {} files", formatBytes(n.used), formatCount(n.files));
            if (drive) { uint64_t used = total.QuadPart - freeB.QuadPart; status += std::format(L"   ·   {} used, {} free", formatBytes(used), formatBytes(freeB.QuadPart)); }
            if (tree_->denied()) status += std::format(L"   ·   {} folders need administrator rights and are not counted", formatCount(tree_->denied()));
            if (tab_ == 3 && !same_.empty()) { uint64_t s = 0; for (auto& g : same_) s += g.wasted(); status = std::format(L"{} groups of identical files   ·   {} in extra copies", formatCount(same_.size()), formatBytes(s)); }
            if (hover_ != disk::kNone) status = std::format(L"{}   ·   {}", tree_->path(hover_), formatBytes(tree_->at(hover_).used));
        }
        ui::Font s; s.size = 12; c.text(status, {16, h - 40, w - 32, 40}, s, p.dim);
    }
    // One blue, deeper folders stepped away from the background; files are neutral. Names and the list carry the identity.
    void tile(ui::Canvas& c, const Block& b) {
        auto& p = colors(); static constexpr uint32_t dark[] = {0x0F4A96, 0x1757AC, 0x1B64BE, 0x2370CD}, light[] = {0xCCE3FD, 0xB6D5F8, 0x9DC8F7, 0x84B9F3};
        bool folder = b.node != disk::kNone && tree_->at(b.node).folder(); ui::Color bg = p.contrast ? p.window : folder ? ui::rgb((p.dark ? dark : light)[std::min(b.depth, 3)]) : ui::mix(p.panel, p.text, .10f);
        bool sel = false; if (b.depth == 0 && b.node != disk::kNone) for (int i : ui::selectedRows(list_)) sel |= kids_[(size_t)i] == b.node;
        float rad = std::min({4.f, b.r.w / 4, b.r.h / 4}); c.fill(b.r, bg, rad);
        if (sel || (b.node != disk::kNone && b.node == hover_) || p.contrast) c.frame(b.r, p.text, sel ? 2.f : 1.f, rad);
        if (b.r.w < 44 || b.r.h < 18) return;
        auto ink = ui::brightness(bg) > .5f ? ui::rgb(0x16181C) : ui::rgb(0xFFFFFF); if (p.contrast) ink = p.text;
        ui::Font f; f.size = 12; f.weight = b.open ? 600 : 400; f.top = true; auto name = b.node == disk::kNone ? std::wstring(L"Smaller items") : tree_->name(b.node);
        c.text(name, {b.r.x + 6, b.r.y + 3, b.r.w - 10, 17}, f, ink);
        if (b.open && b.r.w > 170) { f.align = ui::Align::Right; f.weight = 400; float nw = c.measure(name, f); if (nw + 80 < b.r.w) c.text(formatBytes(b.rest), {b.r.x + 6, b.r.y + 3, b.r.w - 12, 17}, f, ink); }
        else if (!b.open && b.r.h > 38) { f.weight = 400; c.text(formatBytes(b.rest), {b.r.x + 6, b.r.y + 19, b.r.w - 10, 17}, f, ink); }
    }
    std::optional<LRESULT> notify(NMHDR* n) override {
        if (n->code == LVN_GETDISPINFOW && tree_) {
            auto* d = reinterpret_cast<NMLVDISPINFOW*>(n); size_t i = (size_t)d->item.iItem; int col = d->item.iSubItem; std::wstring s; d->item.iImage = I_IMAGENONE;
            auto image = [&](uint32_t k) { auto& x = tree_->at(k); if (d->item.mask & LVIF_IMAGE && !col) { int q = icons_->systemIndex(tree_->path(k), x.folder()); d->item.iImage = q < 0 ? I_IMAGENONE : q; } };
            if (n->idFrom == Children && i < kids_.size()) {
                auto& k = tree_->at(kids_[i]); uint64_t all = tree_->at(here_).used; image(kids_[i]);
                s = col == 0 ? tree_->name(kids_[i]) + (k.denied() ? L"  (not readable)" : k.link() ? L"  (link)" : k.online() ? L"  (online only)" : L"") : col == 1 ? formatBytes(k.used) : all ? std::format(L"{:.1f} %", 100. * (double)k.used / (double)all) : L"";
            } else if (n->idFrom == Files) {
                uint32_t node = disk::kNone;
                if (tab_ == 3 && i < sameRows_.size()) { node = sameRows_[i].node; if (node == disk::kNone) { auto& g = same_[sameRows_[i].group]; s = col == 0 ? std::format(L"{} identical files", g.files.size()) : col == 1 ? formatBytes(g.size) : std::format(L"{} could be freed by keeping one", formatBytes(g.wasted())); } }
                else if (tab_ == 1 && i < large_.size()) node = large_[i];
                if (node != disk::kNone) { image(node); s = col == 0 ? tree_->name(node) : col == 1 ? (tab_ == 3 ? L"" : formatBytes(tree_->at(node).used)) : parentOf(tree_->path(node)); if (tab_ == 3 && col == 0) d->item.iIndent = 1; }
            } else if (n->idFrom == Types && i < types_.size()) {
                auto& t = types_[i]; uint64_t all = tree_->at(0).used; s = col == 0 ? t.type : col == 1 ? formatBytes(t.used) : col == 2 ? formatCount(t.files) : all ? std::format(L"{:.1f} %", 100. * (double)t.used / (double)all) : L"";
            }
            ui::giveText(d, s); return 0;
        }
        if (n->code == LVN_ITEMCHANGED || n->code == LVN_ODSTATECHANGED) { buttons(); if (tab_ == 0) repaint(); return 0; }
        if (n->code == LVN_ITEMACTIVATE) { auto c = chosen(); if (c.size() == 1) { if (tree_->at(c[0]).folder()) go(c[0]); else showInFolder(); } return 0; }
        return {};
    }
    void command(int id, int, HWND) override {
        switch (id) {
            case Pick: chooseRoot(); break;
            case Again: if (state_ != Idle) stop_ = true; else if (!root_.empty()) scan(root_); break;
            case Up: if (tree_ && here_) go(tree_->at(here_).parent); break;
            case TabMap: case TabLarge: case TabTypes: case TabSame: if (tab_ != id - TabMap) { tab_ = id - TabMap; hover_ = disk::kNone; refresh(); } break;
            case Show: showInFolder(); break;
            case Delete: remove(); break;
            case FindSame: compare(); break;
            case PickSame: selectExtras(); break;
        }
    }
    bool key(UINT vk) override {
        if (vk == VK_BACK && tab_ == 0) { command(Up, 0, nullptr); return true; }
        if (vk == VK_F5) { if (state_ == Idle && !root_.empty()) scan(root_); return true; }
        if (vk == VK_DELETE && (GetFocus() == list_ || GetFocus() == files_)) { remove(); return true; }
        if (vk == VK_RETURN && GetFocus() == list_) { auto c = chosen(); if (c.size() == 1 && tree_->at(c[0]).folder()) { go(c[0]); return true; } }
        return false;
    }
    LRESULT handle(UINT m, WPARAM w, LPARAM l) override {
        switch (m) {
            case WM_TIMER: repaint(); return 0;
            case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {px(820), px(480)}; return 0;
            case WM_MOUSEMOVE: {
                auto* b = blockAt(GET_X_LPARAM(l), GET_Y_LPARAM(l)); uint32_t n = b ? b->node : disk::kNone;
                if (n != hover_) { hover_ = n; repaint(); TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h_, 0}; TrackMouseEvent(&t); }
                return 0;
            }
            case WM_MOUSELEAVE: if (hover_ != disk::kNone) { hover_ = disk::kNone; repaint(); } return 0;
            case WM_LBUTTONDOWN: if (auto* b = blockAt(GET_X_LPARAM(l), GET_Y_LPARAM(l)); b && b->node != disk::kNone) {
                uint32_t n = b->node; while (tree_->at(n).parent != here_ && tree_->at(n).parent != disk::kNone) n = tree_->at(n).parent;
                for (size_t i = 0; i < kids_.size(); ++i) if (kids_[i] == n) { ui::selectRow(list_, (int)i); break; }
                SetFocus(list_); } return 0;
            case WM_LBUTTONDBLCLK: if (auto* b = blockAt(GET_X_LPARAM(l), GET_Y_LPARAM(l)); b && b->node != disk::kNone) { uint32_t n = b->node; if (!tree_->at(n).folder()) n = tree_->at(n).parent; if (n != here_) go(n); } return 0;
            case WM_DESTROY: PostQuitMessage(0); return 0;
        }
        return Window::handle(m, w, l);
    }
};

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    auto args = commandArgs(); std::wstring root; int tab = 0; bool pin = false;
    for (size_t i = 0; i < args.size(); ++i) { if (args[i] == L"--pin") pin = true; else if (args[i] == L"--tab" && i + 1 < args.size()) tab = std::clamp(_wtoi(args[++i].c_str()), 0, 3); else root = args[i]; }
    std::unique_ptr<DiskWindow> w;
    return ui::runApp(L"disk", [&] { w = std::make_unique<DiskWindow>(root, tab, pin); return w->open(); });
}
