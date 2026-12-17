#include "manifest.h"
#include "core/fs.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/files/archive.h"
#include <algorithm>
#include <charconv>
#include <format>
#include <set>
namespace wc::setup {
static constexpr uint64_t kMostBytes = 500ull << 20; static constexpr size_t kMostFiles = 500;
static std::string signedText(std::string_view manifest) { return "WinCore update 1\n" + std::string(manifest); }   // so a signature made for something else never fits here
static std::optional<std::vector<uint32_t>> numbers(std::wstring_view v) { std::vector<uint32_t> n; auto s = utf8(v); for (const char *p = s.data(), *e = p + s.size(); p <= e;) { uint32_t x = 0; auto [q, bad] = std::from_chars(p, e, x); if (bad != std::errc{} || q == p || (q != e && *q != '.') || x > 99999) return {}; n.push_back(x); p = q + 1; } return n.size() >= 2 && n.size() <= 4 ? std::optional(n) : std::nullopt; }
int compareVersions(std::wstring_view a, std::wstring_view b) { auto x = numbers(a).value_or(std::vector<uint32_t>{}), y = numbers(b).value_or(std::vector<uint32_t>{}); x.resize(4); y.resize(4); return x < y ? -1 : y < x; }
std::string write(const Manifest& m) {
    Json j = Json::object(), f = Json::array(); j.set(L"product", L"WinCore"); j.set(L"version", m.version); j.set(L"architecture", L"x64"); j.set(L"minWindowsBuild", (double)m.minBuild);
    for (auto& x : m.files) { Json o = Json::object(); o.set(L"name", x.name); o.set(L"size", x.size); o.set(L"sha256", wide(x.sha256)); f.push(std::move(o)); } j.set(L"files", std::move(f)); return j.dump();
}
Result<Manifest> read(std::string_view text) {
    auto j = Json::parse(text); if (!j) return std::unexpected(j.error()); Manifest m; m.version = (*j)[L"version"].str(); m.minBuild = (DWORD)std::clamp((*j)[L"minWindowsBuild"].number(), 0.0, 1e9); uint64_t all = 0; std::set<std::wstring> seen;
    if ((*j)[L"product"].str() != L"WinCore" || (*j)[L"architecture"].str() != L"x64" || !numbers(m.version)) return failWith(L"The file list does not belong to WinCore");
    for (auto& x : (*j)[L"files"].items()) {
        File f{x[L"name"].str(), 0, utf8(x[L"sha256"].str())}; double size = x[L"size"].number(-1); auto safe = files::safeEntryPath(f.name); auto h = unhex(f.sha256);
        if (!safe || *safe != f.name || iequals(f.name, kManifest) || iequals(f.name, kSignature)) return failWith(std::format(L"The file list contains a forbidden name: {}", f.name.substr(0, 80)));
        if (!h || h->size() != 32 || size < 0 || size > (double)kMostBytes || !seen.insert(lower(f.name)).second || seen.size() > kMostFiles) return failWith(std::format(L"The file list is wrong for {}", f.name));
        f.size = (uint64_t)size; f.sha256 = utf8(lower(wide(f.sha256))); all += f.size; m.files.push_back(std::move(f));
    }
    if (!seen.contains(kMain) || all > kMostBytes) return failWith(L"The file list is not complete"); return m;
}
static Status walk(const std::wstring& folder, const std::wstring& below, const std::function<void(std::wstring)>& found, int depth = 0) {
    std::vector<std::wstring> sub; bool link = false; DWORD e = listFolder(join(folder, below), [&](const DirEntry& d) { auto n = below.empty() ? std::wstring(d.name) : join(below, d.name); if (d.link()) link = true; else if (d.folder()) sub.push_back(n); else found(n); return !link; });
    if (e) return fail(L"The folder could not be read", e); if (link || depth > 8) return failWith(L"The folder contains links, which do not belong there"); for (auto& s : sub) if (auto r = walk(folder, s, found, depth + 1); !r) return r; return {};
}
Result<Manifest> describe(const std::wstring& folder, const std::wstring& version) {
    Manifest m{version, kMinBuild, {}}; Status bad; auto r = walk(folder, L"", [&](std::wstring n) { if (iequals(n, kManifest) || iequals(n, kSignature) || !bad) return; auto f = join(folder, n); auto h = sha256File(f); WIN32_FILE_ATTRIBUTE_DATA a{}; if (!h || !GetFileAttributesExW(longPath(f).c_str(), GetFileExInfoStandard, &a)) { bad = failWith(L"Could not read " + n); return; } m.files.push_back({n, (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow, *h}); });
    if (!r) return std::unexpected(r.error()); if (!bad) return std::unexpected(bad.error()); std::ranges::sort(m.files, {}, [](auto& f) { return lower(f.name); }); return read(write(m));
}
Result<Manifest> load(const std::wstring& folder) { auto t = readFile(join(folder, kManifest), 4 << 20); if (!t) return std::unexpected(t.error()); return read(*t); }
Status verify(const std::wstring& folder, const Manifest& m, bool nothingElse) {
    for (auto& f : m.files) { auto h = sha256File(join(folder, f.name)); if (!h) return failWith(std::format(L"{} is missing or cannot be read", f.name), h.error().code); if (*h != f.sha256) return failWith(std::format(L"{} is damaged or was changed", f.name)); }
    if (!nothingElse) return {}; std::set<std::wstring> known{kManifest, kSignature}; for (auto& f : m.files) known.insert(lower(f.name)); std::wstring extra;
    if (auto r = walk(folder, L"", [&](std::wstring n) { if (!known.contains(lower(n))) extra = n; }); !r) return r; if (!extra.empty()) return failWith(std::format(L"{} does not belong to this version", extra)); return {};
}
std::string updateKey() { return WINCORE_UPDATE_KEY; }
std::wstring fingerprint(const std::string& k) { if (k.empty()) return L"none"; auto h = wide(sha256(k)).substr(0, 16); return std::format(L"{} {} {} {}", h.substr(0, 4), h.substr(4, 4), h.substr(8, 4), h.substr(12, 4)); }
Status makeUpdate(const std::wstring& folder, const std::wstring& file, const std::string& key, const std::string& publicKey) {
    auto t = readFile(join(folder, kManifest), 4 << 20); if (!t) return std::unexpected(t.error()); auto m = read(*t); if (!m) return std::unexpected(m.error()); if (auto r = verify(folder, *m, true); !r) return r;
    auto s = sign(signedText(*t), key); if (!s) return std::unexpected(s.error());
    if (!publicKey.empty() && !verifySignature(signedText(*t), *s, publicKey)) return failWith(L"This secret key does not belong to the update key built into the program, so no copy of WinCore would accept the package");
    if (auto r = writeFileAtomic(join(folder, kSignature), *s); !r) return r; ScopeExit tidy([&] { DeleteFileW(join(folder, kSignature).c_str()); });
    std::vector<std::wstring> items; listFolder(folder, [&](const DirEntry& d) { items.push_back(join(folder, d.name)); return true; }); files::CopyProgress p; std::atomic<bool> stop{false}; auto zip = file + L".zip"; DeleteFileW(zip.c_str());
    if (auto r = files::createArchive(zip, items, p, stop); !r.ok()) { DeleteFileW(zip.c_str()); return r.failed.empty() ? failWith(L"The package could not be written") : Status(std::unexpected(r.failed[0].error)); }
    return MoveFileExW(zip.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) ? Status{} : fail(L"The package could not be given its name");
}
static Result<Manifest> unpack(const std::wstring& file, const std::string& key, const std::wstring& to, bool onlyList) {
    if (key.empty()) return failWith(L"This copy of WinCore was built without an update key, so it cannot check updates and refuses them"); std::atomic<bool> stop{false};
    auto l = files::listArchive(file, stop); if (!l) return failWith(L"This is not an update package", l.error().code); uint64_t all = 0; for (auto& i : *l) all += i.size; if (l->size() > kMostFiles * 2 || all > kMostBytes + (8 << 20)) return failWith(L"This package is far too big for an update");
    auto out = [&](std::vector<std::wstring> only) -> Status { files::ExtractOptions o; o.only = std::move(only); files::CopyProgress p; auto r = files::extractArchive(file, to, o, p, stop); return r.ok() && !r.skipped ? Status{} : r.failed.empty() ? failWith(L"The package could not be read") : Status(failWith(L"The package is damaged: " + r.failed[0].error.text())); };
    if (auto r = out({kManifest, kSignature}); !r) return std::unexpected(r.error()); auto t = readFile(join(to, kManifest), 4 << 20); auto s = readFile(join(to, kSignature), 4096); if (!t || !s) return failWith(L"This package is not signed, so it is refused");
    if (!verifySignature(signedText(*t), utf8(trim(wide(*s))), key)) return failWith(L"The signature of this package is wrong. It was changed or does not come from the maker of this copy of WinCore"); auto m = read(*t); if (!m || onlyList) return m;
    std::vector<std::wstring> names; for (auto& f : m->files) names.push_back(f.name); for (auto& i : *l) if (!i.folder && !iequals(i.path, kManifest) && !iequals(i.path, kSignature) && std::ranges::none_of(names, [&](auto& n) { return n == i.path; })) return failWith(std::format(L"The package contains {}, which was not signed", i.path));
    if (auto r = out(names); !r) return std::unexpected(r.error()); if (auto r = verify(to, *m, true); !r) return std::unexpected(r.error()); return m;
}
Result<Manifest> inspectUpdate(const std::wstring& file, const std::string& key) { auto to = tempFolder(L"wincore-look"); ScopeExit tidy([&] { (void)removeTree(to); }); return unpack(file, key, to, true); }
Result<Manifest> unpackUpdate(const std::wstring& file, const std::string& key, const std::wstring& to) { if (exists(to)) return failWith(L"The folder for unpacking already exists"); auto r = unpack(file, key, to, false); if (!r) (void)removeTree(to); return r; }
}
