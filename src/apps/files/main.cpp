// Files: a tabbed file manager.
//   wincore-files [folder] [--select file] [--search text] [--pin]
// Copying, moving and archives run on their own threads, one job after the other. Deleting means the Recycle Bin.
#include "core/fs.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/files/archive.h"
#include "engine/files/folder.h"
#include "engine/files/shell.h"
#include "exchange.h"
#include "ui/icons.h"
#include <windowsx.h>
#include <algorithm>
#include <deque>
#include <future>
#include <unordered_set>
using namespace wc;
using files::Item;
using ui::Rect;

// Where a tab is: "This PC" (all empty), a folder, inside an archive, or search results.
struct Place {
    std::wstring path, archive, inside, query;
    bool operator==(const Place&) const = default;
    bool home() const { return path.empty() && archive.empty() && query.empty(); }
    bool real() const { return !path.empty() && archive.empty() && query.empty(); }
    std::wstring title() const { return !query.empty() ? L"Search: " + query : !archive.empty() ? (inside.empty() ? nameOf(archive) : nameOf(inside)) : path.empty() ? L"This PC" : parentOf(path).empty() ? path : nameOf(path); }
    std::wstring address() const { return !archive.empty() ? (inside.empty() ? archive : join(archive, inside)) : path; }
};
struct Tab { Place at; std::vector<Place> back, ahead; };
struct Task {
    std::wstring title; files::CopyProgress progress; std::atomic<bool> stop{false}; ULONGLONG started = 0;
    std::function<files::CopyResult(Task&)> work; std::function<void(const files::CopyResult&)> after;
};

class FilesWindow : public ui::Window {
    enum Id { Back = 1, Ahead, Up, Reload, Address, Search, Everywhere, Menu, New, Copy, Cut, Paste, Rename, Delete, Extract, Compress, Side, List, Text, Cancel, AddTab, CloseTab, TabBase = 1000 };
    static constexpr float kSide = 184, kPreview = 296, kTop = 122;
    std::vector<Tab> tabs_; size_t tab_ = 0; std::vector<HWND> tabButtons_;
    std::vector<Item> items_; files::Sort sort_ = files::Sort::Name; bool desc_ = false, loading_ = false; std::wstring problem_, note_; uint64_t total_ = 0;
    std::shared_ptr<std::atomic<bool>> loadStop_ = std::make_shared<std::atomic<bool>>(false); uint64_t ticket_ = 0; ULONGLONG loadTook_ = 0, loadedAt_ = 0; bool again_ = false;
    std::vector<files::ArchiveItem> inArchive_; std::wstring archiveRead_; std::wstring wantSelected_; bool wantEdit_ = false;
    struct Link { std::wstring name, path; }; std::vector<Link> side_;
    files::Details details_; std::wstring detailsFor_; uint64_t detailTicket_ = 0;
    std::deque<std::shared_ptr<Task>> tasks_; std::jthread worker_; files::FolderWatch watch_; DropTarget* drop_ = nullptr;
    HWND back_{}, ahead_{}, up_{}, reload_{}, address_{}, search_{}, everywhere_{}, menu_{}, commands_[8]{}, sideList_{}, list_{}, text_{}, cancel_{}, add_{}, close_{};
    bool hidden_ = false, preview_ = true, pin_ = false; int typeWidth_ = 0; std::unique_ptr<ui::Icons> icons_; std::wstring firstSearch_;
public:
    FilesWindow(std::wstring start, std::wstring select, std::wstring search, bool pin) : wantSelected_(std::move(select)), pin_(pin), firstSearch_(std::move(search)) { if (!start.empty()) tabs_.push_back({{start}}); }
    ~FilesWindow() override {
        *loadStop_ = true; watch_.stop(); if (!tasks_.empty()) tasks_.front()->stop = true; if (worker_.joinable()) worker_.join();
        if (drop_) { drop_->Release(); }
    }
    bool open() {
        if (!create(L"Files", WS_OVERLAPPEDWINDOW, 0, 1180, 720)) return false;
        auto c = Config::load(); hidden_ = c.on(L"files.showHidden"); preview_ = c.on(L"files.showPreview");
        icons_ = std::make_unique<ui::Icons>(dispatcher(), [this] { InvalidateRect(list_, nullptr, FALSE); InvalidateRect(sideList_, nullptr, FALSE); if (preview_) repaint(); });
        using B = ui::Button;
        back_ = button(Back, L"Back (Alt+Left)", B::Flat, 0xE72B); ahead_ = button(Ahead, L"Forward (Alt+Right)", B::Flat, 0xE72A); up_ = button(Up, L"Up one folder (Alt+Up)", B::Flat, 0xE74A); reload_ = button(Reload, L"Read again (F5)", B::Flat, 0xE72C);
        address_ = edit(Address, L"Type a folder"); search_ = edit(Search, L"Search (Ctrl+F)"); everywhere_ = button(Everywhere, L"All drives", B::Toggle); menu_ = button(Menu, L"View options", B::Flat, 0xE713);
        static const struct { int id; const wchar_t* text; wchar_t glyph; } cmd[] = {{New, L"New folder", 0xE8F4}, {Copy, L"Copy", 0xE8C8}, {Cut, L"Cut", 0xE8C6}, {Paste, L"Paste", 0xE77F}, {Rename, L"Rename", 0xE8AC}, {Delete, L"Delete", 0xE74D}, {Extract, L"Extract", 0xE8B7}, {Compress, L"Compress", 0xE7B8}};
        for (int i = 0; i < 8; ++i) commands_[i] = button(cmd[i].id, cmd[i].text, B::Normal, cmd[i].glyph);
        sideList_ = list(Side, LVS_SINGLESEL | LVS_SHAREIMAGELISTS | LVS_NOCOLUMNHEADER, {{L"Places", kSide - 20}});
        list_ = list(List, LVS_SHAREIMAGELISTS | LVS_EDITLABELS, {{L"Name", 330.f}, {L"Size", -90.f}, {L"Type", 110.f}, {L"Changed", 158.f}});
        for (HWND l : {sideList_, list_}) ListView_SetImageList(l, ui::Icons::systemImages(false), LVSIL_SMALL);
        text_ = edit(Text, L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL); show(text_, false); cancel_ = button(Cancel, L"Cancel");
        add_ = button(AddTab, L"New tab (Ctrl+T)", B::Flat, 0xE710); close_ = button(CloseTab, L"Close tab (Ctrl+W)", B::Flat, 0xE711);
        if (tabs_.empty() && c.on(L"files.restoreTabs")) for (auto& p : c.list(L"files.tabs")) if (isFolder(p) && tabs_.size() < 20) tabs_.push_back({{p}});
        if (tabs_.empty()) tabs_.push_back({{isFolder(knownFolder(FOLDERID_Downloads)) ? knownFolder(FOLDERID_Downloads) : L""}});
        drop_ = new DropTarget(h_, [this](POINT p) { return folderAt(p); }, [this](Incoming in, std::wstring to) { transfer(std::move(in.paths), to, in.move); });
        RegisterDragDrop(h_, drop_);
        loadPlaces(); applyLook(); tabStrip(); layout(); appear(pin_); cleanOld(); load();
        if (!firstSearch_.empty()) { ui::setText(search_, firstSearch_); startSearch(); } else SetFocus(list_);
        return true;
    }
private:
    Tab& tab() { return tabs_[tab_]; }
    const Place& here() const { return tabs_[tab_].at; }
    std::wstring pathOf(const Item& i) const { return !i.where.empty() ? i.where : here().archive.empty() ? join(here().path, i.name) : here().inside.empty() ? i.name : here().inside + L"\\" + i.name; }
    std::vector<size_t> picked() const { std::vector<size_t> v; for (int i : ui::selectedRows(list_)) if ((size_t)i < items_.size()) v.push_back((size_t)i); return v; }
    std::vector<std::wstring> pickedPaths() const { std::vector<std::wstring> v; for (auto i : picked()) v.push_back(pathOf(items_[i])); return v; }

    // ------------------------------------------------------------ moving around
    void go(Place p, bool remember = true) {
        if (p == here()) { load(); return; }
        if (remember) { tab().back.push_back(here()); tab().ahead.clear(); if (tab().back.size() > 100) tab().back.erase(tab().back.begin()); }
        if (p.query.empty()) ui::setText(search_, L"");
        tab().at = std::move(p); items_.clear(); ui::setRows(list_, 0, false); if (wantSelected_.empty()) note_.clear(); load(); tabStrip();
    }
    void step(std::vector<Place>& from, std::vector<Place>& to) { if (from.empty()) return; to.push_back(here()); auto p = from.back(); from.pop_back(); go(std::move(p), false); }
    void up() {
        auto p = here(); if (p.home()) return;
        if (!p.query.empty()) p.query.clear();
        else if (!p.archive.empty()) { if (p.inside.empty()) { wantSelected_ = p.archive; p.path = parentOf(p.archive); p.archive.clear(); } else p.inside = p.inside.find(L'\\') == std::wstring::npos ? L"" : p.inside.substr(0, p.inside.rfind(L'\\')); }
        else { wantSelected_ = p.path; p.path = parentOf(p.path); }
        go(p);
    }
    void goTyped() {
        auto raw = trim(ui::textOf(address_)); wchar_t b[4096]; if (raw.size() > 1 && raw.front() == L'"' && raw.back() == L'"') raw = raw.substr(1, raw.size() - 2);
        if (raw.empty() || iequals(raw, L"This PC")) { go({}); return; }
        if (ExpandEnvironmentStringsW(raw.c_str(), b, 4096)) raw = b;
        if (raw.size() == 2 && raw[1] == L':') raw += L'\\';
        auto p = fullPath(raw);
        if (isFolder(p)) go({p}); else if (exists(p)) { if (files::isArchive(p)) go({parentOf(p), p}); else { wantSelected_ = p; go({parentOf(p)}); } }
        else { ui::tell(h_, L"This folder was not found", p, true); SetFocus(address_); return; }
        SetFocus(list_);
    }
    void startSearch() { auto q = trim(ui::textOf(search_)); auto p = here(); if (!p.archive.empty()) { p.archive.clear(); p.inside.clear(); } p.query = q; if (checked(everywhere_)) p.path.clear(); if (q.empty() && here().query.empty()) return; go(p, here().query.empty()); }

    // Reading happens on another thread; only the newest request may fill the list.
    void load() {
        *loadStop_ = true; loadStop_ = std::make_shared<std::atomic<bool>>(false); auto mine = ++ticket_; loading_ = true; problem_.clear(); auto p = here();
        if (p.real()) watch_.start(p.path, [d = dispatcher(), this] { d->post([this] { changed(); }); }); else watch_.stop();
        if (!p.archive.empty() && iequals(p.archive, archiveRead_)) { fill(mine, archiveRows(p), L"", 0, {}); return; }
        controls(); repaint();
        std::thread([this, d = dispatcher(), stop = loadStop_, mine, p, hidden = hidden_, sort = sort_, desc = desc_] {
            (void)CoInitializeEx(nullptr, COINIT_MULTITHREADED); auto t = GetTickCount64(); std::vector<Item> v; std::wstring bad, note; uint64_t total = 0; std::vector<files::ArchiveItem> inside;
            if (!p.query.empty()) { auto f = files::findItems(p.path, p.query, 5000, hidden, *stop); v = std::move(f.items); total = f.total; bad = f.problem; note = f.indexed ? L"found in the index" : L"read from the disk, because background search is off"; }
            else if (!p.archive.empty()) { auto a = files::listArchive(p.archive, *stop); if (a) inside = std::move(*a); else bad = a.error().text(); }
            else if (p.path.empty()) v = files::drives();
            else if (auto r = files::readFolder(p.path, hidden, *stop)) { v = std::move(*r); files::sortItems(v, sort, desc); } else bad = r.error().text();
            CoUninitialize();
            d->post([this, mine, v = std::move(v), bad, total, note, inside = std::move(inside), p, took = GetTickCount64() - t]() mutable {
                if (mine != ticket_) return;
                loadTook_ = took; if (!p.archive.empty()) { inArchive_ = std::move(inside); archiveRead_ = bad.empty() ? p.archive : L""; v = archiveRows(p); }
                fill(mine, std::move(v), bad, total, note);
            });
        }).detach();
    }
    std::vector<Item> archiveRows(const Place& p) const {
        std::vector<Item> v; std::unordered_set<std::wstring> folders; auto base = p.inside.empty() ? L"" : p.inside + L"\\";
        for (auto& a : inArchive_) {
            if (!istarts(a.path, base) || a.path.size() <= base.size()) continue;
            auto rest = a.path.substr(base.size()); size_t cut = rest.find(L'\\');
            if (cut != rest.npos || a.folder) { auto n = rest.substr(0, cut); if (folders.insert(lower(n)).second) v.push_back({n, 0, 0, FILE_ATTRIBUTE_DIRECTORY}); }   // many archives do not list their folders
            else v.push_back({rest, a.size, (uint64_t)a.modified.dwHighDateTime << 32 | a.modified.dwLowDateTime, 0});
        }
        files::sortItems(v, sort_, desc_); return v;
    }
    void fill(uint64_t mine, std::vector<Item> v, const std::wstring& bad, uint64_t total, const std::wstring& note) {
        if (mine != ticket_) return;
        std::unordered_set<std::wstring> keep; std::wstring focus; bool same = !items_.empty();
        if (same && items_.size() < 200000) { for (auto i : picked()) keep.insert(pathOf(items_[i])); int f = ListView_GetNextItem(list_, -1, LVNI_FOCUSED); if (f >= 0 && (size_t)f < items_.size()) focus = pathOf(items_[(size_t)f]); }   // whole paths: search results can hold the same name twice
        items_ = std::move(v); problem_ = bad; total_ = total; if (!note.empty()) note_ = note; loading_ = false; loadedAt_ = GetTickCount64();
        LVCOLUMNW c{}; c.mask = LVCF_TEXT; c.pszText = const_cast<wchar_t*>(!here().query.empty() ? L"Folder" : here().home() ? L"Free" : L"Type"); ListView_SetColumn(list_, 2, &c);
        ui::setRows(list_, (int)items_.size(), same); ui::sortArrow(list_, (int)sort_, desc_); int scroll = -1;
        if (same) { ListView_SetItemState(list_, -1, 0, LVIS_SELECTED); if (!keep.empty() || !focus.empty()) for (size_t i = 0; i < items_.size(); ++i) { auto p = pathOf(items_[i]); if (keep.contains(p)) ListView_SetItemState(list_, (int)i, LVIS_SELECTED, LVIS_SELECTED); if (p == focus) ListView_SetItemState(list_, (int)i, LVIS_FOCUSED, LVIS_FOCUSED); } }
        if (!wantSelected_.empty()) { for (size_t i = 0; i < items_.size(); ++i) if (iequals(pathOf(items_[i]), wantSelected_)) scroll = (int)i; if (scroll >= 0) { ui::selectRow(list_, scroll); if (std::exchange(wantEdit_, false)) ListView_EditLabel(list_, scroll); } wantSelected_.clear(); }
        controls(); selectionChanged(); repaint();
        if (std::exchange(again_, false)) changed();
    }
    void changed() {   // something in the folder changed: read it again, but never more than a tenth of the time
        if (loading_) { again_ = true; return; }
        if (ListView_GetEditControl(list_)) { SetTimer(h_, 2, 1000, nullptr); return; }
        auto wait = loadTook_ * 9; auto since = GetTickCount64() - loadedAt_;
        if (since < wait) SetTimer(h_, 2, (UINT)std::min<ULONGLONG>(wait - since, 60000), nullptr); else load();
    }
    void sortBy(int col) {
        auto s = (files::Sort)col; if (s == sort_) desc_ = !desc_; else { sort_ = s; desc_ = s == files::Sort::Size || s == files::Sort::Modified; }
        if (here().home()) return;
        if (!here().query.empty()) { files::sortItems(items_, sort_, desc_); ui::sortArrow(list_, (int)sort_, desc_); ui::setRows(list_, (int)items_.size(), false); } else load();
    }
    void loadPlaces() {
        std::thread([this, d = dispatcher()] {
            std::vector<Link> v{{L"This PC", L""}};
            for (auto& [n, id] : std::initializer_list<std::pair<const wchar_t*, GUID>>{{L"Desktop", FOLDERID_Desktop}, {L"Downloads", FOLDERID_Downloads}, {L"Documents", FOLDERID_Documents}, {L"Pictures", FOLDERID_Pictures}, {L"Music", FOLDERID_Music}, {L"Videos", FOLDERID_Videos}, {L"Home folder", FOLDERID_Profile}}) if (auto p = knownFolder(id); isFolder(p)) v.push_back({n, p});
            for (auto& i : files::drives()) v.push_back({i.name, i.where});
            d->post([this, v = std::move(v)]() mutable { side_ = std::move(v); ui::setRows(sideList_, (int)side_.size()); });
        }).detach();
    }

    // ------------------------------------------------------------ opening
    void openPlace() { int i = ListView_GetNextItem(sideList_, -1, LVNI_SELECTED); if (i >= 0 && (size_t)i < side_.size()) go({side_[(size_t)i].path}); }
    void openRow(size_t i) {
        if (i >= items_.size()) return;
        auto& it = items_[i]; auto p = pathOf(it); auto at = here();
        if (!at.archive.empty()) { if (it.folder()) { at.inside = p; go(at); } else openFromArchive(p); return; }
        if (it.folder()) { go({p}); return; }
        if (files::isArchive(p)) { go({parentOf(p), p}); return; }
        if (auto r = openWithShell(p, {}, nullptr, h_); !r && r.error().code != ERROR_CANCELLED) ui::tell(h_, L"Windows could not open \"" + it.name + L"\"", r.error().text(), true);
    }
    std::wstring openedFolder() const { return join(dataDir(), L"opened"); }
    Handle opened_;   // held while any window is open, so a second window never removes files the first one opened
    void cleanOld() { opened_ = Handle(CreateMutexW(nullptr, FALSE, sessionName(L"FilesOpened").c_str())); if (GetLastError() != ERROR_ALREADY_EXISTS) if (auto r = removeTree(openedFolder()); !r) logWarn(L"Old opened files stay: {}", r.error().text()); }
    void openFromArchive(const std::wstring& inside) {
        auto to = join(openedFolder(), std::to_wstring(GetTickCount64()));
        run(L"Opening " + nameOf(inside), [a = here().archive, inside, to](Task& t) { files::ExtractOptions o; o.only = {inside}; return files::extractArchive(a, to, o, t.progress, t.stop); },
            [this, to, inside](const files::CopyResult& r) { if (r.files) { auto f = files::safeEntryPath(inside); SetFileAttributesW(join(to, *f).c_str(), FILE_ATTRIBUTE_READONLY); if (auto s = openWithShell(join(to, *f), {}, nullptr, h_); !s && s.error().code != ERROR_CANCELLED) ui::tell(h_, L"Windows could not open the file", s.error().text(), true); } });
    }

    // ------------------------------------------------------------ jobs
    void run(std::wstring title, std::function<files::CopyResult(Task&)> work, std::function<void(const files::CopyResult&)> after = {}) {
        auto t = std::make_shared<Task>(); t->title = std::move(title); t->work = std::move(work); t->after = std::move(after); tasks_.push_back(t);
        if (tasks_.size() == 1) next();
        layout(); repaint();
    }
    void next() {
        if (tasks_.empty()) { KillTimer(h_, 1); layout(); repaint(); return; }
        auto t = tasks_.front(); t->started = GetTickCount64(); SetTimer(h_, 1, 150, nullptr); if (worker_.joinable()) worker_.join();
        worker_ = std::jthread([this, t, d = dispatcher()] { auto r = std::make_shared<files::CopyResult>(t->work(*t)); d->post([this, t, r] { tasks_.pop_front(); finished(*t, *r); next(); }); });
    }
    void finished(Task& t, const files::CopyResult& r) {
        if (t.after) t.after(r);
        if (r.cancelled && r.failed.empty()) note_ = L"Cancelled. Finished files were kept"; else note_ = std::format(L"Done: {} files, {}", formatCount(r.files), formatBytes(r.bytes)) + (r.skipped ? std::format(L", {} skipped", r.skipped) : L"");
        if (r.failed.empty()) return;
        std::wstring s; for (size_t i = 0; i < r.failed.size() && i < 8; ++i) s += nameOf(r.failed[i].path) + L"\n     " + r.failed[i].error.text() + L"\n"; if (r.failed.size() > 8) s += std::format(L"…and {} more", r.failed.size() - 8);
        note_ = std::format(L"{} items had a problem", r.failed.size()); ui::tell(h_, std::format(L"{}: {} items had a problem", t.title, r.failed.size()), s, true);
    }
    // Lets a worker thread ask the user, and gives up when the job is stopped.
    auto asker(Task& t) {
        return [this, d = dispatcher(), stop = &t.stop](const std::wstring& from, const std::wstring& to, bool& all) {
            auto answer = std::make_shared<std::promise<std::pair<files::Conflict, bool>>>(); auto f = answer->get_future();
            d->post([this, answer, from, to] { bool every = false; auto c = askConflict(h_, from, to, every); answer->set_value({c, every}); });
            while (f.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready) if (*stop) return files::Conflict::Stop;
            auto [c, every] = f.get(); all = every; return c;
        };
    }
    void transfer(std::vector<std::wstring> from, const std::wstring& to, bool move, bool clear = false) {
        if (from.empty() || to.empty()) return;
        auto what = from.size() == 1 ? nameOf(from[0]) : formatCount(from.size()) + L" items"; int threads = Config::load().num(L"files.copyThreads");
        run((move ? L"Moving " : L"Copying ") + what, [this, from, to, move, threads](Task& t) { files::CopyOptions o; o.move = move; o.threads = threads; o.ask = asker(t); return files::copyItems(from, to, o, t.progress, t.stop); },
            [this, from, to, move, clear](const files::CopyResult& r) {
                if (clear && r.ok()) clearClipboard();
                if (!r.denied) return;
                std::vector<std::wstring> left; for (auto& p : from) if (exists(p)) left.push_back(p);
                if (!left.empty() && ui::question(h_, L"This place needs administrator rights", to + L"\n\nWindows can do this copy instead. It will ask for your permission first.", L"Let Windows do it") == ui::Answer::First)
                    if (auto s = files::copyWithWindows(h_, left, to, move); !s) ui::tell(h_, L"Windows could not finish", s.error().text(), true);
            });
    }

    // ------------------------------------------------------------ commands
    void copy(bool cut) { auto p = pickedPaths(); if (p.empty() || !here().archive.empty()) return; if (auto r = putOnClipboard(p, cut); !r) ui::tell(h_, L"Nothing was copied", r.error().text(), true); else { note_ = std::format(L"{} {} ready to paste", formatCount(p.size()), p.size() == 1 ? L"item" : L"items"); repaint(); } }
    void paste() { if (!here().real()) return; auto in = fromClipboard(); if (in.paths.empty()) { note_ = L"The clipboard holds no files"; repaint(); return; } transfer(in.paths, here().path, in.move, in.move); }
    void remove() {
        if (!here().archive.empty() || here().home()) return;
        auto p = pickedPaths(); if (p.empty()) return;
        if (auto ok = files::mayRemove(p); !ok) { ui::tell(h_, L"This cannot be deleted here", ok.error().text(), true); return; }
        if (ui::question(h_, p.size() == 1 ? L"Move \"" + nameOf(p[0]) + L"\" to the Recycle Bin?" : std::format(L"Move {} items to the Recycle Bin?", formatCount(p.size())), p[0] + (p.size() > 1 ? std::format(L"\nand {} more", p.size() - 1) : L""), L"Move to Recycle Bin") != ui::Answer::First) return;
        if (auto r = files::recycle(h_, p); !r) ui::tell(h_, L"Not everything was moved", r.error().text(), true); else note_ = std::format(L"{} items moved to the Recycle Bin", r->done.size());
        if (!here().real()) load();
    }
    void newFolder() { if (!here().real()) return; auto r = files::newFolder(h_, here().path); if (!r) { ui::tell(h_, L"No folder was made", r.error().text(), true); return; } wantSelected_ = *r; wantEdit_ = true; SetFocus(list_); load(); }
    void extract() {
        std::vector<std::wstring> archives, only; auto at = here();
        if (!at.archive.empty()) { archives = {at.archive}; only = pickedPaths(); } else for (auto& p : pickedPaths()) if (files::isArchive(p)) archives.push_back(p);
        if (archives.empty()) return;
        auto base = parentOf(archives[0]); auto a = ui::question(h_, archives.size() == 1 ? L"Extract \"" + nameOf(archives[0]) + L"\"" : std::format(L"Extract {} archives", archives.size()), only.empty() ? L"Everything inside goes into a new folder named after the archive." : std::format(L"{} selected items go into a new folder named after the archive.", only.size()), L"Extract here", L"Choose a folder…");
        if (a == ui::Answer::Cancel) return;
        if (a == ui::Answer::Second) { auto f = ui::pickFolder(h_, L"Extract to"); if (!f) return; base = *f; }
        for (auto& z : archives) {
            auto n = nameOf(z), to = files::freeName(join(base, n.substr(0, n.rfind(L'.'))));
            run(L"Extracting " + n, [this, z, to, only](Task& t) { files::ExtractOptions o; o.only = only; o.ask = asker(t); return files::extractArchive(z, to, o, t.progress, t.stop); }, [this, to](const files::CopyResult& r) { if (r.files && here().real() && iequals(here().path, parentOf(to))) { wantSelected_ = to; load(); } });
        }
    }
    void compress() {
        auto p = pickedPaths(); if (p.empty() || !here().archive.empty() || here().home()) return;
        RECT r; GetWindowRect(commands_[7], &r); int k = ui::menu(h_, {r.left, r.bottom}, {{1, L"ZIP  (opens everywhere)"}, {2, L"7z  (smaller, slower)"}}); if (!k) return;
        auto n = nameOf(p[0]); if (p.size() > 1) n = here().real() && !parentOf(here().path).empty() ? nameOf(here().path) : L"Archive"; else if (!isFolder(p[0]) && n.rfind(L'.') > 0 && n.rfind(L'.') != n.npos) n = n.substr(0, n.rfind(L'.'));
        auto to = files::freeName(join(parentOf(p[0]), n + (k == 1 ? L".zip" : L".7z")));
        run(L"Compressing to " + nameOf(to), [p, to](Task& t) { return files::createArchive(to, p, t.progress, t.stop); }, [this, to](const files::CopyResult& q) { if (q.ok() && here().real()) { wantSelected_ = to; load(); } });
    }
    void viewMenu() {
        RECT r; GetWindowRect(menu_, &r); auto c = Config::load(); bool tabs = c.on(L"files.restoreTabs");
        std::vector<int> on; if (hidden_) on.push_back(1); if (preview_) on.push_back(2); if (tabs) on.push_back(3);
        int k = ui::menu(h_, {r.left, r.bottom}, {{1, L"Show hidden files"}, {2, L"Preview pane (Alt+P)"}, {3, L"Open the same tabs next time"}}, on);
        if (k == 1) { hidden_ = !hidden_; save(L"files.showHidden", hidden_); load(); } if (k == 2) togglePreview(); if (k == 3) save(L"files.restoreTabs", !tabs);
    }
    void save(const wchar_t* key, Json v) { if (pin_) return; if (auto r = Config::set(key, std::move(v)); !r) logWarn(L"{} was not saved: {}", key, r.error().text()); }
    void togglePreview() { preview_ = !preview_; save(L"files.showPreview", preview_); layout(); selectionChanged(); repaint(); }
    void context(POINT at) {
        auto p = picked(); std::vector<std::pair<int, std::wstring>> m; bool real = here().archive.empty() && !here().home();
        if (p.empty()) m = {{Paste, L"Paste"}, {New, L"New folder"}, {Reload, L"Read again"}, {0, L""}, {204, L"Copy this folder's path"}};
        else {
            m = {{200, L"Open"}}; if (p.size() == 1 && items_[p[0]].folder() && here().archive.empty()) m.push_back({201, L"Open in new tab"});
            if (p.size() == 1 && !items_[p[0]].folder() && real) m.push_back({202, L"Open with…"}); if (!here().query.empty() && p.size() == 1) m.push_back({203, L"Show in its folder"});
            if (real) for (auto& x : std::initializer_list<std::pair<int, std::wstring>>{{0, L""}, {Cut, L"Cut"}, {Copy, L"Copy"}, {204, L"Copy path"}, {0, L""}, {Compress, L"Compress…"}}) m.push_back(x);
            if (IsWindowEnabled(commands_[6])) m.push_back({Extract, L"Extract…"}); if (real) for (auto& x : std::initializer_list<std::pair<int, std::wstring>>{{0, L""}, {Rename, L"Rename"}, {Delete, L"Delete"}}) m.push_back(x);
            if (p.size() == 1 && here().archive.empty()) for (auto& x : std::initializer_list<std::pair<int, std::wstring>>{{0, L""}, {205, L"Properties"}}) m.push_back(x);
        }
        int k = ui::menu(h_, at, m); if (!k) return;
        auto path = p.empty() ? here().address() : pathOf(items_[p[0]]);
        if (k == 200) openRow(p[0]); else if (k == 201) addTab({path}); else if (k == 203) { wantSelected_ = path; go({parentOf(path)}); }
        else if (k == 202) { OPENASINFO o{path.c_str(), nullptr, OAIF_EXEC | OAIF_HIDE_REGISTRATION}; SHOpenWithDialog(h_, &o); }
        else if (k == 204) { std::wstring s; if (p.empty()) s = path; else for (auto& x : pickedPaths()) s += (s.empty() ? L"" : L"\r\n") + x; ui::copyText(h_, s); }
        else if (k == 205) SHObjectProperties(h_, SHOP_FILEPATH, path.c_str(), nullptr); else command(k, 0, nullptr);
    }

    // ------------------------------------------------------------ tabs
    void tabStrip() {
        while (tabButtons_.size() < tabs_.size()) tabButtons_.push_back(button(TabBase + (int)tabButtons_.size(), L"", ui::Button::Tab, 0xE8B7));
        for (size_t i = 0; i < tabButtons_.size(); ++i) { show(tabButtons_[i], i < tabs_.size()); if (i < tabs_.size()) { ui::setText(tabButtons_[i], tabs_[i].at.title()); check(tabButtons_[i], i == tab_); } }
        ui::setText(address_, here().home() ? L"This PC" : here().address()); SetWindowTextW(h_, (here().title() + L" - Files").c_str()); layout();
    }
    void addTab(Place p) { if (tabs_.size() >= 20) { note_ = L"20 tabs is the limit"; repaint(); return; } tabs_.insert(tabs_.begin() + (ptrdiff_t)tab_ + 1, Tab{std::move(p)}); choose(tab_ + 1); }
    void choose(size_t i) { tab_ = i % tabs_.size(); items_.clear(); ui::setRows(list_, 0, false); ui::setText(search_, here().query); note_.clear(); tabStrip(); load(); }
    void closeTab(size_t i) { if (tabs_.size() == 1) { SendMessageW(h_, WM_CLOSE, 0, 0); return; } tabs_.erase(tabs_.begin() + (ptrdiff_t)i); if (tab_ > i || tab_ == tabs_.size()) --tab_; choose(tab_); }

    // ------------------------------------------------------------ look
    void controls() {
        auto& p = here(); bool real = p.real(), some = !picked().empty(), plain = p.archive.empty() && !p.home();
        EnableWindow(back_, !tab().back.empty()); EnableWindow(ahead_, !tab().ahead.empty()); EnableWindow(up_, !p.home());
        bool zip = !p.archive.empty(); if (!zip && plain) for (auto i : picked()) zip |= files::isArchive(items_[i].name) && !items_[i].folder();
        bool on[] = {real, some && plain, some && plain, real, plain && picked().size() == 1, some && plain, zip, some && plain}; for (int i = 0; i < 8; ++i) EnableWindow(commands_[i], on[i]);
    }
    void selectionChanged() {
        controls(); if (!preview_) { show(text_, false); repaint(); return; }
        auto p = picked(); std::wstring path = p.size() == 1 && here().archive.empty() ? pathOf(items_[p[0]]) : L"";
        if (path == detailsFor_) { repaint(); return; }
        detailsFor_ = path; details_ = {}; show(text_, false); auto mine = ++detailTicket_; repaint(); if (path.empty() || here().home()) return;
        std::thread([this, d = dispatcher(), path, mine] { (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); auto r = files::details(path); CoUninitialize(); d->post([this, mine, r = std::move(r)]() mutable { if (mine != detailTicket_) return; details_ = std::move(r); layout(); ui::setText(text_, details_.text); show(text_, preview_ && !details_.text.empty()); repaint(); }); }).detach();
    }
    float bottom() const { return client().h - 32 - (tasks_.empty() ? 0 : 52); }
    float previewX() const { return client().w - (preview_ ? kPreview : 0); }
    void layout() override {
        if (!close_) return;
        auto c = client(); size_t n = tabs_.size(); float w = std::min(190.f, (c.w - 100) / (float)n); for (size_t i = 0; i < n; ++i) place(tabButtons_[i], {10 + w * (float)i, 7, w - 4, 30});
        place(add_, {12 + w * (float)n, 7, 30, 30}); place(close_, {44 + w * (float)n, 7, 30, 30});
        place(back_, {10, 44, 32, 32}); place(ahead_, {44, 44, 32, 32}); place(up_, {78, 44, 32, 32}); place(reload_, {112, 44, 32, 32});
        float sw = std::clamp(c.w * .22f, 160.f, 280.f), sx = c.w - 10 - 34 - 130 - sw; place(address_, {158, 51, sx - 158 - 18, 20}); place(search_, {sx, 51, sw - 10, 20}); place(everywhere_, {sx + sw + 8, 46, 118, 28}); place(menu_, {c.w - 42, 44, 32, 32});
        static const float widths[] = {110, 80, 70, 80, 94, 84, 90, 108}; float x = 10; for (int i = 0; i < 8; ++i) { place(commands_[i], {x, 84, widths[i], 28}); x += widths[i] + 6; }
        float b = bottom(); place(sideList_, {8, kTop, kSide - 12, b - kTop - 2}); place(list_, {kSide, kTop, previewX() - kSide - 8, b - kTop - 2}); fitColumns(); stretchColumn(sideList_, 0, 100);
        float ty = kTop + 250 + 20.f * (float)std::min<size_t>(details_.facts.size(), 8); place(text_, {previewX() + 12, ty, kPreview - 24, std::max(0.f, b - ty - 8)});
        place(cancel_, {c.w - 106, b + 10, 96, 32}); show(cancel_, !tasks_.empty());
    }
    void paint(ui::Canvas& c) override {
        auto& p = colors(); auto w = c.width(), h = c.height(), b = bottom(); ui::Font f; f.size = 12;
        c.fill({0, 0, w, 40}, p.panel); RECT a, s; for (auto [e, r] : {std::pair{address_, &a}, {search_, &s}}) { GetWindowRect(e, r); MapWindowPoints(nullptr, h_, reinterpret_cast<POINT*>(r), 2); Rect q{dip(r->left) - 8, dip(r->top) - 6, dip(r->right - r->left) + 16, 30}; c.fill(q, p.control, 6); c.frame(q, GetFocus() == e ? p.accent : p.border, 1, 6); }
        c.line(0, kTop - 5, w, kTop - 5, p.border); c.line(kSide - 5, kTop - 5, kSide - 5, b, p.border); c.line(0, b, w, b, p.border);
        if (!tasks_.empty()) {
            auto& t = *tasks_.front(); auto& g = t.progress; uint64_t all = g.totalBytes, done = std::min<uint64_t>(g.bytes, all); double part = all ? (double)done / (double)all : 0, secs = (double)(GetTickCount64() - t.started) / 1000;
            auto left = g.counting ? std::format(L"{}   counting… {} files", t.title, formatCount(g.totalFiles)) : std::format(L"{}   {} of {}, file {} of {}{}", t.title, formatBytes(done), formatBytes(all), formatCount(std::min<uint64_t>(g.files + 1, g.totalFiles)), formatCount(g.totalFiles), secs > 1 ? L"   " + formatBytes((uint64_t)((double)done / secs)) + L"/s" : L"");
            if (tasks_.size() > 1) left += std::format(L"   ({} waiting)", tasks_.size() - 1);
            c.text(left, {16, b + 8, w - 140, 18}, f, p.text); Rect bar{16, b + 32, w - 140, 6}; c.fill(bar, p.control, 3); if (part > 0) c.fill({bar.x, bar.y, std::max(6.f, bar.w * (float)part), 6}, p.accent, 3); c.line(0, h - 32, w, h - 32, p.border);
        }
        std::wstring status = loading_ ? L"Reading…" : std::format(L"{} items", formatCount(items_.size())); auto sel = picked();
        if (!here().query.empty() && !loading_) status = total_ > items_.size() ? std::format(L"{} of {} results", formatCount(items_.size()), formatCount(total_)) : std::format(L"{} results", formatCount(total_));
        if (!sel.empty()) { uint64_t bytes = 0; bool folders = false; for (auto i : sel) { bytes += items_[i].folder() ? 0 : items_[i].size; folders |= items_[i].folder(); } status += std::format(L"   ·   {} selected", formatCount(sel.size())); if (!folders && !here().home()) status += L", " + formatBytes(bytes); }
        ULARGE_INTEGER room{}; if (here().real() && GetDiskFreeSpaceExW(here().path.c_str(), &room, nullptr, nullptr)) status += L"   ·   " + formatBytes(room.QuadPart) + L" free";
        c.text(status, {16, h - 32, w / 2, 32}, f, p.dim); ui::Font r = f; r.align = ui::Align::Right; c.text(note_, {w / 2, h - 32, w / 2 - 16, 32}, r, p.dim);
        if (!problem_.empty() || (items_.empty() && !loading_)) { ui::Font m; m.size = 14; m.align = ui::Align::Center; m.wrap = true; show(list_, false); c.text(!problem_.empty() ? problem_ : !here().query.empty() ? L"Nothing found" : L"This folder is empty", {kSide + 20, kTop + 40, previewX() - kSide - 40, 80}, m, p.dim); } else if (!IsWindowVisible(list_)) show(list_, true);
        if (!preview_) return;
        float x = previewX(); c.line(x, kTop - 5, x, b, p.border); c.clip({x, kTop, kPreview, b - kTop});
        if (detailsFor_.empty()) { ui::Font m; m.size = 13; m.align = ui::Align::Center; m.wrap = true; c.text(sel.size() > 1 ? std::format(L"{} items selected", sel.size()) : L"Select a file to see a preview", {x + 20, kTop + 60, kPreview - 40, 60}, m, p.dim); }
        else {
            Rect pic{x + 28, kTop + 8, kPreview - 56, 170}; if (HBITMAP t = icons_->thumbnail(detailsFor_, px(pic.w))) c.bitmap(t, pic);
            ui::Font n; n.size = 14; n.weight = 600; n.align = ui::Align::Center; c.text(nameOf(detailsFor_), {x + 12, kTop + 188, kPreview - 24, 22}, n, p.text);
            for (size_t i = 0; i < details_.facts.size() && i < 8; ++i) { float y = kTop + 222 + 20.f * (float)i; c.text(details_.facts[i].first, {x + 16, y, 80, 18}, f, p.dim); c.text(details_.facts[i].second, {x + 98, y, kPreview - 112, 18}, f, p.text); }
        }
        c.unclip();
    }
    std::wstring folderAt(POINT s) const {
        RECT r; GetWindowRect(list_, &r); LVHITTESTINFO t{}; t.pt = s;
        GetWindowRect(sideList_, &r); if (PtInRect(&r, s)) { ScreenToClient(sideList_, &t.pt); int i = ListView_HitTest(sideList_, &t); return i >= 0 && (size_t)i < side_.size() ? side_[(size_t)i].path : L""; }
        if (here().home()) return {}; if (!here().archive.empty() || !here().query.empty()) return {};
        ScreenToClient(list_, &t.pt); int i = ListView_HitTest(list_, &t); if (i >= 0 && (size_t)i < items_.size() && items_[(size_t)i].folder() && (t.flags & LVHT_ONITEM)) return pathOf(items_[(size_t)i]);
        return here().path;
    }

    std::optional<LRESULT> notify(NMHDR* n) override {
        if (n->code == LVN_GETDISPINFOW) {
            auto* d = reinterpret_cast<NMLVDISPINFOW*>(n); size_t i = (size_t)d->item.iItem; std::wstring s;
            auto image = [&](const std::wstring& p, bool folder) { if (d->item.mask & LVIF_IMAGE) { int k = icons_->systemIndex(p, folder); d->item.iImage = k < 0 ? I_IMAGENONE : k; } };
            if (n->idFrom == Side && i < side_.size()) { s = side_[i].name; if (d->item.mask & LVIF_IMAGE) { int k = icons_->placeIndex(side_[i].path); d->item.iImage = k < 0 ? I_IMAGENONE : k; } }
            if (n->idFrom == List && i < items_.size()) {
                auto& it = items_[i]; bool home = here().home(); switch (d->item.iSubItem) {
                    case 0: s = it.name; if (home) { if (d->item.mask & LVIF_IMAGE) { int k = icons_->placeIndex(it.where); d->item.iImage = k < 0 ? I_IMAGENONE : k; } } else image( it.name.empty() ? L"" : extOf(it.name) == L"exe" || extOf(it.name) == L"lnk" || extOf(it.name) == L"ico" ? pathOf(it) : it.name, it.folder()); break;
                    case 1: s = home ? (it.size ? formatBytes(it.size) : L"") : it.folder() ? L"" : formatBytes(it.size); break;
                    case 2: s = home ? (it.size ? formatBytes(it.modified) : L"not ready") : !here().query.empty() ? parentOf(it.where) : files::typeText(it); break;
                    case 3: if (!home && it.modified) s = formatTime({(DWORD)it.modified, (DWORD)(it.modified >> 32)}); break; }
            }
            ui::giveText(d, s); return 0;
        }
        if (n->idFrom == Side) { if (n->code == NM_CLICK) { openPlace(); return 0; } return {}; }
        if (n->idFrom != List) return {};
        switch (n->code) {
            case LVN_ITEMCHANGED: case LVN_ODSTATECHANGED: SetTimer(h_, 3, 60, nullptr); return 0;   // selecting many rows sends many of these
            case LVN_COLUMNCLICK: sortBy(reinterpret_cast<NMLISTVIEW*>(n)->iSubItem); return 0;
            case LVN_ITEMACTIVATE: { int i = reinterpret_cast<NMITEMACTIVATE*>(n)->iItem; if (i >= 0) openRow((size_t)i); return 0; }
            case LVN_ODFINDITEMW: { auto* f = reinterpret_cast<NMLVFINDITEMW*>(n); if (!(f->lvfi.flags & LVFI_STRING) || items_.empty()) return -1; for (size_t k = 0, c = items_.size(); k < c; ++k) { size_t i = ((size_t)std::max(0, f->iStart) + k) % c; if (istarts(items_[i].name, f->lvfi.psz)) return (LRESULT)i; } return -1; }
            case LVN_BEGINLABELEDITW: { if (!here().archive.empty() || here().home()) return TRUE; auto& it = items_[(size_t)reinterpret_cast<NMLVDISPINFOW*>(n)->item.iItem]; size_t dot = it.folder() ? it.name.npos : it.name.rfind(L'.'); if (HWND e = ListView_GetEditControl(list_)) PostMessageW(e, EM_SETSEL, 0, dot == it.name.npos || !dot ? -1 : (LPARAM)dot); return FALSE; }
            case LVN_ENDLABELEDITW: { auto* d = reinterpret_cast<NMLVDISPINFOW*>(n); if (!d->item.pszText || (size_t)d->item.iItem >= items_.size()) return FALSE; std::wstring to = trim(d->item.pszText); auto& it = items_[(size_t)d->item.iItem]; if (to == it.name) return FALSE; auto from = pathOf(it);
                dispatcher()->post([this, from, to] { if (auto r = files::rename(h_, from, to); !r) ui::tell(h_, L"The name was not changed", r.error().text(), true); else wantSelected_ = join(parentOf(from), to); load(); }); return FALSE; }
            case LVN_BEGINDRAG: if (here().archive.empty() && !here().home()) { if (auto d = dataFor(pickedPaths())) { DWORD e = 0; SHDoDragDrop(h_, d.Get(), nullptr, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &e); } } return 0;
            case NM_RCLICK: { POINT p; GetCursorPos(&p); context(p); return 0; }
        }
        return {};
    }
    void command(int id, int code, HWND from) override {
        if (id >= TabBase) { if ((size_t)(id - TabBase) < tabs_.size() && (size_t)(id - TabBase) != tab_) choose((size_t)(id - TabBase)); return; }
        if (from == address_ || from == search_) { if (code == EN_SETFOCUS || code == EN_KILLFOCUS) repaint(); return; }
        switch (id) {
            case Back: step(tab().back, tab().ahead); break; case Ahead: step(tab().ahead, tab().back); break; case Up: up(); break; case Reload: archiveRead_.clear(); load(); break;
            case Everywhere: if (!here().query.empty()) startSearch(); break; case Menu: viewMenu(); break; case New: newFolder(); break; case Copy: copy(false); break; case Cut: copy(true); break; case Paste: paste(); break;
            case Rename: if (auto p = picked(); p.size() == 1) { SetFocus(list_); ListView_EditLabel(list_, (int)p[0]); } break;
            case Delete: remove(); break; case Extract: extract(); break; case Compress: compress(); break; case Cancel: if (!tasks_.empty()) tasks_.front()->stop = true; break;
            case AddTab: addTab(here()); break; case CloseTab: closeTab(tab_); break;
        }
    }
    // In a narrow window the type gives way first, because the ending of the name says nearly the same. typeWidth_: what it gets back later.
    void fitColumns() {
        RECT r; GetClientRect(list_, &r); int others = ListView_GetColumnWidth(list_, 1) + ListView_GetColumnWidth(list_, 3) + px(130 + 20), now = ListView_GetColumnWidth(list_, 2), room = std::max(0, (int)r.right - others); room = room < px(76) ? 0 : room;
        if (now > room) { if (!typeWidth_) typeWidth_ = now; ListView_SetColumnWidth(list_, 2, room); } else if (typeWidth_ && now < typeWidth_) { ListView_SetColumnWidth(list_, 2, std::min(room, typeWidth_)); if (room >= typeWidth_) typeWidth_ = 0; }
        stretchColumn(list_, 0, 120);
    }
    bool key(UINT vk) override {
        HWND f = GetFocus(); bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0, inList = f == list_;
        if (ListView_GetEditControl(list_)) return false;
        if (alt) switch (vk) { case VK_LEFT: command(Back, 0, nullptr); return true; case VK_RIGHT: command(Ahead, 0, nullptr); return true; case VK_UP: up(); return true; case 'P': togglePreview(); return true; case VK_RETURN: if (auto p = pickedPaths(); p.size() == 1 && here().archive.empty()) SHObjectProperties(h_, SHOP_FILEPATH, p[0].c_str(), nullptr); return true; default: return false; }
        if (ctrl) switch (vk) {
            case 'T': addTab(here()); return true; case 'W': closeTab(tab_); return true; case 'L': SetFocus(address_); Edit_SetSel(address_, 0, -1); return true; case 'F': SetFocus(search_); Edit_SetSel(search_, 0, -1); return true;
            case VK_TAB: choose(shift ? tab_ + tabs_.size() - 1 : tab_ + 1); return true; case 'N': if (shift) { newFolder(); return true; } return false;
            case 'A': if (inList) { ListView_SetItemState(list_, -1, LVIS_SELECTED, LVIS_SELECTED); return true; } return false;
            case 'C': if (inList) { copy(false); return true; } return false; case 'X': if (inList) { copy(true); return true; } return false; case 'V': if (inList) { paste(); return true; } return false; }
        switch (vk) {
            case VK_RETURN: if (f == address_) { goTyped(); return true; } if (f == search_) { startSearch(); return true; } if (f == sideList_) { openPlace(); return true; } if (inList) { if (auto p = picked(); p.size() == 1) openRow(p[0]); return true; } return false;
            case VK_ESCAPE: if (f == search_ && !here().query.empty()) { up(); SetFocus(list_); return true; } if (f == address_ || f == search_) { tabStrip(); SetFocus(list_); return true; } return false;
            case VK_F5: command(Reload, 0, nullptr); return true; case VK_F2: command(Rename, 0, nullptr); return true; case VK_DELETE: if (inList) { remove(); return true; } return false; case VK_BACK: if (inList) { up(); return true; } return false;
            case VK_APPS: if (inList) { RECT r; GetWindowRect(list_, &r); context({r.left + 40, r.top + 60}); return true; } return false;
        }
        return false;
    }
    LRESULT handle(UINT m, WPARAM w, LPARAM l) override {
        switch (m) {
            case WM_TIMER: if (w == 1) repaint(); else { KillTimer(h_, w); if (w == 2) changed(); if (w == 3) selectionChanged(); } return 0;
            case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {px(884), px(480)}; return 0;
            case WM_XBUTTONUP: command(GET_XBUTTON_WPARAM(w) == XBUTTON1 ? Back : Ahead, 0, nullptr); return TRUE;
            case WM_DEVICECHANGE: loadPlaces(); if (here().home()) load(); return TRUE;
            case WM_CLOSE:
                if (!tasks_.empty() && ui::question(h_, L"Files are still being worked on", tasks_.front()->title + L"\n\nFinished files are kept. A file that is only half done is removed, and its original stays.", L"Stop and close", {}, true) != ui::Answer::First) return 0;
                if (Config::load().on(L"files.restoreTabs")) { Json t = Json::array(); for (auto& x : tabs_) if (x.at.real()) t.push(x.at.path); save(L"files.tabs", std::move(t)); }
                RevokeDragDrop(h_); DestroyWindow(h_); return 0;
            case WM_DESTROY: PostQuitMessage(0); return 0;
        }
        return Window::handle(m, w, l);
    }
};

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    auto args = commandArgs(); std::wstring start, select, search; bool pin = false;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--pin") pin = true; else if (args[i] == L"--select" && i + 1 < args.size()) { select = fullPath(args[++i]); start = parentOf(select); } else if (args[i] == L"--search" && i + 1 < args.size()) search = args[++i]; else start = fullPath(args[i]);
    }
    std::unique_ptr<FilesWindow> w;
    return ui::runApp(L"files", [&] { w = std::make_unique<FilesWindow>(start, select, search, pin); return w->open(); });
}
