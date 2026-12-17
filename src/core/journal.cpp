#include "journal.h"
#include "config.h"
#include "fs.h"
#include "log.h"
#include "text.h"
#include <powrprof.h>
#include <shellapi.h>
#include <algorithm>
#include <format>
namespace wc::journal {

RegValue RegValue::text(const std::wstring& s, DWORD type) {
    RegValue v; v.type = type; auto* p = reinterpret_cast<const uint8_t*>(s.c_str()); v.data.assign(p, p + (s.size() + 1) * sizeof(wchar_t)); return v;
}
RegValue RegValue::number(DWORD n) { RegValue v; v.type = REG_DWORD; auto* p = reinterpret_cast<const uint8_t*>(&n); v.data.assign(p, p + 4); return v; }
std::wstring RegValue::asText() const {
    std::wstring s(data.size() / sizeof(wchar_t), 0);
    if (!s.empty()) memcpy(s.data(), data.data(), s.size() * sizeof(wchar_t));
    while (!s.empty() && !s.back()) s.pop_back();
    return s;
}
std::optional<RegValue> readRegistry(HKEY root, const std::wstring& key, const std::wstring& name) {
    Key k;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE, k.put())) return {};
    for (;;) {
        DWORD type = 0, n = 0;
        if (RegQueryValueExW(k.get(), name.c_str(), nullptr, &type, nullptr, &n)) return {};
        RegValue v; v.data.resize(n);
        LSTATUS r = RegQueryValueExW(k.get(), name.c_str(), nullptr, &type, v.data.data(), &n);
        if (r == ERROR_MORE_DATA) continue;
        if (r) return {};
        v.type = type; v.data.resize(n); return v;
    }
}

// Each kind knows how to read its present state as JSON and how to put a saved state back. Null means "did not exist".
namespace {
struct Kind { std::function<Json(const Json&)> read; std::function<Status(const Json&, const Json&)> write; std::function<std::wstring(const Json&)> describe; };

Json regToJson(const std::optional<RegValue>& v) {
    if (!v) return {};
    Json j = Json::object(); j.set(L"type", (int)v->type); j.set(L"data", wide(hex(v->data.data(), v->data.size()))); return j;
}
Status writeReg(const Json& t, const Json& v) {
    auto key = t[L"key"].str(), name = t[L"name"].str();
    Key k;
    if (v.isNull()) {
        LSTATUS r = RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_SET_VALUE, k.put());
        if (!r) r = RegDeleteValueW(k.get(), name.c_str());
        return r && r != ERROR_FILE_NOT_FOUND ? Status(fail(L"Could not remove a registry value", (DWORD)r)) : Status();
    }
    auto data = unhex(utf8(v[L"data"].str()));
    if (!data) return failWith(L"The saved registry value is damaged");
    LSTATUS r = RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, k.put(), nullptr);
    if (!r) r = RegSetValueExW(k.get(), name.c_str(), 0, (DWORD)v[L"type"].integer(), data->data(), (DWORD)data->size());
    if (r) return fail(L"Could not write a registry value", (DWORD)r);
    return {};
}
Handle openSame(const Json& t, DWORD access) {   // the same process, not a new one that got its number
    Handle p(OpenProcess(access | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)t[L"pid"].number()));
    FILETIME c, x, y, z;
    if (!p || !GetProcessTimes(p.get(), &c, &x, &y, &z) || std::format(L"{:08x}{:08x}", c.dwHighDateTime, c.dwLowDateTime) != t[L"started"].str()) return {};
    return p;
}
const Kind* kind(const std::wstring& name) {
    static const std::vector<std::pair<std::wstring, Kind>> all = {
        {L"registry", {[](const Json& t) { return regToJson(readRegistry(HKEY_CURRENT_USER, t[L"key"].str(), t[L"name"].str())); }, writeReg,
                       [](const Json& t) { return L"HKCU\\" + t[L"key"].str() + L" → " + t[L"name"].str(); }}},
        {L"file", {[](const Json& t) -> Json { return exists(t[L"to"].str()) && !exists(t[L"from"].str()) ? Json(L"moved") : exists(t[L"from"].str()) ? Json(L"home") : Json(L"gone"); },
                   [](const Json& t, const Json& v) -> Status {
                       bool home = v.str() == L"home"; auto a = t[home ? L"to" : L"from"].str(), b = t[home ? L"from" : L"to"].str();
                       if (auto r = makeFolders(parentOf(b)); !r) return r;
                       if (!MoveFileExW(longPath(a).c_str(), longPath(b).c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) return fail(L"Could not move a file");
                       return {}; },
                   [](const Json& t) { return L"Moved " + t[L"from"].str(); }}},
        {L"taskbar", {[](const Json&) -> Json { APPBARDATA d{sizeof d}; return bool(SHAppBarMessage(ABM_GETSTATE, &d) & ABS_AUTOHIDE); },
                      [](const Json&, const Json& v) -> Status {
                          APPBARDATA d{sizeof d}; d.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
                          if (!d.hWnd) return failWith(L"The Windows taskbar is not running");
                          d.lParam = v.boolean() ? ABS_AUTOHIDE : ABS_ALWAYSONTOP;
                          SHAppBarMessage(ABM_SETSTATE, &d);
                          return {}; },
                      [](const Json&) { return std::wstring(L"Windows taskbar auto-hide"); }}},
        {L"power", {[](const Json&) -> Json { GUID* g = nullptr; if (PowerGetActiveScheme(nullptr, &g)) return {}; LocalMem m(g); return guidText(*g); },
                    [](const Json&, const Json& v) -> Status {
                        auto g = parseGuid(v.str());
                        if (!g) return failWith(L"The saved power plan is damaged");
                        if (DWORD r = PowerSetActiveScheme(nullptr, &*g)) return fail(L"Could not change the power plan", r);
                        return {}; },
                    [](const Json&) { return std::wstring(L"Power plan"); }}},
        {L"priority", {[](const Json& t) -> Json { auto p = openSame(t, 0); return p ? Json((double)GetPriorityClass(p.get())) : Json(); },
                       [](const Json& t, const Json& v) -> Status {
                           auto p = openSame(t, PROCESS_SET_INFORMATION);
                           if (!p) return fail(L"Could not open the program");
                           if (!SetPriorityClass(p.get(), (DWORD)v.number())) return fail(L"Could not change a program's priority");
                           return {}; },
                       [](const Json& t) { return std::format(L"Priority of {} ({})", t[L"program"].str(), (DWORD)t[L"pid"].number()); }}},
    };
    for (auto& [n, k] : all) if (n == name) return &k;
    return nullptr;
}

Result<Json> loadAll() {
    auto t = readFile(file(), 16 << 20);
    if (!t) return t.error().code == ERROR_FILE_NOT_FOUND || t.error().code == ERROR_PATH_NOT_FOUND ? Result<Json>(Json::array()) : std::unexpected(t.error());
    auto j = Json::parse(*t);
    if (!j || !j->isArray()) return failWith(L"The list of changes is damaged");
    return j;
}
Status saveAll(const Json& j) { return writeFileAtomic(file(), j.dump()); }

Status change(const std::wstring& owner, const wchar_t* kindName, Json target, Json after) {
    NamedLock lock(sessionName(L"Journal"), 5000);
    if (!lock.held()) return failWith(L"Another WinCore program is busy", ERROR_TIMEOUT);
    auto* k = kind(kindName);
    auto all = loadAll();
    if (!all) return std::unexpected(all.error());   // without a working journal nothing may be changed
    Json before = k->read(target);
    if (before == after) return {};
    Json* entry = nullptr; int id = 1;
    for (auto& e : all->items()) {
        id = std::max(id, e[L"id"].integer() + 1);
        if (e[L"kind"].str() == kindName && e[L"target"] == target) entry = &e;
    }
    Json previous = *all;
    if (entry && (*entry)[L"after"] == before) entry->set(L"after", after);   // ours already: the first old value stays
    else {
        if (entry) std::erase_if(all->items(), [&](auto& e) { return &e == entry; });   // changed by someone else since: start over
        Json e = Json::object();
        e.set(L"id", id); e.set(L"owner", owner); e.set(L"kind", kindName); e.set(L"target", target); e.set(L"before", before); e.set(L"after", after);
        all->push(std::move(e));
    }
    if (auto r = saveAll(*all); !r) return r;
    if (auto r = k->write(target, after); !r) { (void)saveAll(previous); return r; }
    logInfo(L"Changed for {}: {}", owner, k->describe(target));
    return {};
}
Undone undoWhere(const std::function<bool(const Json&)>& match) {
    Undone u;
    NamedLock lock(sessionName(L"Journal"), 5000);
    auto all = loadAll();
    if (!lock.held() || !all) { u.failed = 1; u.notes.push_back(lock.held() ? all.error().text() : L"Another WinCore program is busy"); return u; }
    auto& v = all->items();
    for (size_t i = v.size(); i-- > 0;) {   // newest first
        if (!match(v[i])) continue;
        auto* k = kind(v[i][L"kind"].str());
        const Json target = v[i][L"target"], before = v[i][L"before"], after = v[i][L"after"];
        bool done = true;
        if (!k) { ++u.leftAlone; u.notes.push_back(L"Unknown kind of change: " + v[i][L"kind"].str()); }
        else if (Json now = k->read(target); now == before) ++u.restored;   // never applied, or already back
        else if (now != after) { ++u.leftAlone; u.notes.push_back(k->describe(target) + L": changed by you or another program since, left alone"); }
        else if (auto r = k->write(target, before); r) ++u.restored;
        else { done = false; ++u.failed; u.notes.push_back(k->describe(target) + L": " + r.error().text()); }
        if (done) v.erase(v.begin() + (ptrdiff_t)i);
    }
    if (auto r = saveAll(*all); !r) u.notes.push_back(r.error().text());
    if (u.restored + u.leftAlone + u.failed) logInfo(L"Undo: {} restored, {} left alone, {} failed", u.restored, u.leftAlone, u.failed);
    for (auto& n : u.notes) logWarn(L"Undo: {}", n);
    return u;
}
}  // namespace

std::wstring file() { return join(dataDir(), L"changes.json"); }
static Json regTarget(const std::wstring& key, const std::wstring& name) { Json t = Json::object(); t.set(L"key", key); t.set(L"name", name); return t; }
Status setRegistry(const std::wstring& o, const std::wstring& key, const std::wstring& name, const RegValue& v) { return change(o, L"registry", regTarget(key, name), regToJson(v)); }
Status deleteRegistry(const std::wstring& o, const std::wstring& key, const std::wstring& name) { return change(o, L"registry", regTarget(key, name), Json()); }
Status moveFile(const std::wstring& o, const std::wstring& from, const std::wstring& to) {
    if (exists(to)) return failWith(L"A file with that name is already there", ERROR_FILE_EXISTS);
    if (!exists(from)) return failWith(L"The file is gone", ERROR_FILE_NOT_FOUND);
    Json t = Json::object(); t.set(L"from", from); t.set(L"to", to); return change(o, L"file", t, L"moved");
}
Status setTaskbarAutoHide(const std::wstring& o, bool on) { return change(o, L"taskbar", Json::object(), on); }
Status setPowerPlan(const std::wstring& o, const GUID& g) { return change(o, L"power", Json::object(), guidText(g)); }
Status setPriority(const std::wstring& o, DWORD pid, DWORD cls) {
    Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    FILETIME c, x, y, z; wchar_t path[1024]; DWORD n = 1024;
    if (!p || !GetProcessTimes(p.get(), &c, &x, &y, &z)) return fail(L"Could not open the program");
    Json t = Json::object(); t.set(L"pid", (double)pid); t.set(L"started", std::format(L"{:08x}{:08x}", c.dwHighDateTime, c.dwLowDateTime));
    t.set(L"program", QueryFullProcessImageNameW(p.get(), 0, path, &n) ? nameOf(path) : std::wstring(L"?"));
    return change(o, L"priority", t, (double)cls);
}
std::vector<Change> pending(const std::wstring& owner) {
    std::vector<Change> v; auto all = loadAll();
    if (all) for (auto& e : all->items())
        if (owner.empty() || e[L"owner"].str() == owner) {
            auto* k = kind(e[L"kind"].str());
            v.push_back({e[L"id"].integer(), e[L"owner"].str(), e[L"kind"].str(), k ? k->describe(e[L"target"]) : L"?", e[L"target"], e[L"before"]});
        }
    return v;
}
Undone undo(const std::wstring& owner) { return undoWhere([&](const Json& e) { return owner.empty() || e[L"owner"].str() == owner; }); }
Undone undoOne(int id) { return undoWhere([&](const Json& e) { return e[L"id"].integer() == id; }); }
}
