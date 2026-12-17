#include "test.h"
#include "core/config.h"
#include "core/journal.h"
#include "core/system.h"
#include "engine/files/archive.h"
#include "engine/hub/recovery.h"
#include "engine/hub/supervisor.h"
#include "engine/setup/setup.h"
#include <algorithm>
#include <atomic>
using namespace wc; using namespace wc::setup;
static const Say quiet = [](const std::wstring&) {};
static Places places() { auto p = standardPlaces(); p.app = join(test::folder(), L"Programs\\WinCore"); p.startMenu = join(test::folder(), L"Menu \x0623"); p.uninstallKey = L"Software\\WinCoreTests\\Uninstall"; p.patience = 400; return p; }
static std::wstring release(const std::wstring& version, const char* says = nullptr) {   // the test program plays the part of every WinCore program
    auto f = join(test::folder(), L"release-" + version); (void)makeFolders(join(f, L"docs")); for (auto* n : {L"wincore.exe", L"wincore-cli.exe"}) CopyFileW(exePath().c_str(), join(f, n).c_str(), FALSE);
    (void)writeFileAtomic(join(f, L"version.txt"), says ? says : "WinCore " + utf8(version)); (void)writeFileAtomic(join(f, L"docs\\guide.md"), "guide " + utf8(version)); auto m = describe(f, version); if (!m) return {}; (void)writeFileAtomic(join(f, kManifest), write(*m)); return f;
}
static std::string versionOf(const Places& p) { auto m = load(p.app); return m ? utf8(m->version) : "none"; }
TEST(setup_versions_and_lists) {
    CHECK(compareVersions(L"1.2.10", L"1.2.9") > 0); CHECK(compareVersions(L"1.2", L"1.2.0") == 0); CHECK(compareVersions(L"0.9", L"1.0") < 0);
    Manifest m{L"1.0.0", 1, {{L"wincore.exe", 3, std::string(64, 'a')}, {L"docs\\x.md", 0, std::string(64, 'b')}}}; auto r = read(write(m)); REQUIRE(r); CHECK_EQ(r->files.size(), 2u); CHECK_EQ(r->version, L"1.0.0");
    auto refused = [&](auto change) { auto x = m; change(x); return !read(write(x)); };
    CHECK(refused([](Manifest& x) { x.files[1].name = L"..\\evil.exe"; })); CHECK(refused([](Manifest& x) { x.files[1].name = L"C:\\evil.exe"; })); CHECK(refused([](Manifest& x) { x.files[1].name = L"a/b"; })); CHECK(refused([](Manifest& x) { x.files[1].name = L"WINCORE.exe"; }));
    CHECK(refused([](Manifest& x) { x.files[1].name = L"manifest.sig"; })); CHECK(refused([](Manifest& x) { x.files[1].sha256 = "12"; })); CHECK(refused([](Manifest& x) { x.files[0].name = L"other.exe"; })); CHECK(refused([](Manifest& x) { x.files[1].size = 600ull << 20; })); CHECK(refused([](Manifest& x) { x.version = L"1.x"; })); CHECK(!read("{}")); CHECK(!read("")); CHECK(fingerprint("ab").size() == 19);
}
TEST(setup_install_and_remove) {
    auto p = places(); auto from = release(L"1.0.0"); REQUIRE(!from.empty()); CHECK(!installed(p)); CHECK(!uninstall(p, false, quiet)); CHECK_OK(install(from, p, quiet)); CHECK(installed(p)); CHECK_EQ(versionOf(p), "1.0.0"); CHECK(!exists(p.staged()));
    CHECK(exists(join(p.startMenu, L"WinCore Files.lnk"))); CHECK(exists(join(p.startMenu, L"Restore Windows desktop.lnk"))); auto v = journal::readRegistry(HKEY_CURRENT_USER, p.uninstallKey, L"DisplayVersion"); REQUIRE(v); CHECK_EQ(v->asText(), L"1.0.0"); auto un = journal::readRegistry(HKEY_CURRENT_USER, p.uninstallKey, L"UninstallString"); CHECK(un && un->asText().ends_with(L"--uninstall"));
    auto newer = release(L"1.1.0"); CHECK_OK(install(newer, p, quiet)); CHECK_EQ(versionOf(p), "1.1.0"); CHECK(!install(from, p, quiet)); CHECK_EQ(versionOf(p), "1.1.0"); CHECK_OK(goBack(p, quiet)); CHECK_EQ(versionOf(p), "1.0.0"); CHECK_OK(goBack(p, quiet)); CHECK_EQ(versionOf(p), "1.1.0");
    CHECK_OK(writeFileAtomic(join(p.app, L"my notes.txt"), "mine")); CHECK_OK(writeFileAtomic(join(p.app, L"docs\\mine.txt"), "mine")); CHECK_OK(journal::setRegistry(L"startup", L"Software\\WinCoreTests", L"value", journal::RegValue::text(L"x")));
    auto r = uninstall(p, false, quiet); REQUIRE(r); CHECK(r->files >= 8); CHECK_EQ(r->left.size(), 2u); CHECK(exists(join(p.app, L"my notes.txt"))); CHECK(exists(join(p.app, L"docs\\mine.txt"))); CHECK(!exists(join(p.app, L"wincore.exe"))); CHECK(!exists(p.old())); CHECK(!exists(p.startMenu)); CHECK(journal::pending().empty()); CHECK(!journal::readRegistry(HKEY_CURRENT_USER, p.uninstallKey, L"DisplayName")); CHECK(!journal::readRegistry(HKEY_CURRENT_USER, L"Software\\WinCoreTests", L"value"));
    CHECK(!install(from, p, quiet));   // the folder now holds files of the user, so it is not touched
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\WinCoreTests");
}
TEST(setup_refuses_bad_releases) {
    auto p = places(); auto from = release(L"1.0.0"); CHECK_OK(writeFileAtomic(join(from, L"docs\\guide.md"), "changed")); CHECK(!install(from, p, quiet)); CHECK(!exists(p.app)); CHECK(!exists(p.staged())); DeleteFileW(join(from, L"docs\\guide.md").c_str()); CHECK(!install(from, p, quiet)); CHECK(!exists(p.app)); CHECK(!install(test::folder(), p, quiet)); p.app = join(from, L"inside"); CHECK(!install(from, p, quiet));
    p = places(); auto good = release(L"2.0.0"); CHECK_OK(install(good, p, quiet)); auto busy = runProgram(join(p.app, L"wincore.exe"), {L"--wait"}, CREATE_NO_WINDOW); REQUIRE(busy); auto r = install(release(L"2.1.0"), p, quiet); CHECK(!r); CHECK_EQ(versionOf(p), "2.0.0"); CHECK(!exists(p.staged()));   // a program that does not close is never killed
    CHECK_EQ(WaitForSingleObject(busy->get(), 0), (DWORD)WAIT_TIMEOUT); TerminateProcess(busy->get(), 0); WaitForSingleObject(busy->get(), 3000); CHECK_OK(install(release(L"2.1.0"), p, quiet)); CHECK(uninstall(p, false, quiet).has_value()); CHECK(!exists(p.app)); RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\WinCoreTests");
}
TEST(setup_updates) {
    auto p = places(); auto k = makeKeyPair(), other = makeKeyPair(); REQUIRE(k && other); CHECK_OK(install(release(L"1.0.0"), p, quiet)); auto pack = join(test::folder(), L"u.wcupdate"); auto next = release(L"1.1.0"); CHECK(!makeUpdate(next, pack, k->privateKey, other->publicKey)); CHECK(!exists(pack)); CHECK_OK(makeUpdate(next, pack, k->privateKey, k->publicKey)); CHECK(!exists(join(next, kSignature))); CHECK_EQ(k->publicKey.size(), 144u);
    auto m = inspectUpdate(pack, k->publicKey); REQUIRE(m); CHECK_EQ(m->version, L"1.1.0"); CHECK(!inspectUpdate(pack, other->publicKey)); CHECK(!inspectUpdate(pack, "")); CHECK(!update(pack, p, quiet, {"", true})); CHECK(!update(pack, p, quiet, {other->publicKey, true})); CHECK_EQ(versionOf(p), "1.0.0");
    CHECK_OK(update(pack, p, quiet, {k->publicKey, true})); CHECK_EQ(versionOf(p), "1.1.0"); CHECK_EQ(*readFile(join(p.app, L"docs\\guide.md")), "guide 1.1.0"); CHECK(exists(p.old())); CHECK(!exists(p.app + L".unpacked"));
    CHECK(!update(pack, p, quiet, {k->publicKey, true})); auto older = join(test::folder(), L"o.wcupdate"); CHECK_OK(makeUpdate(release(L"1.0.5"), older, k->privateKey)); CHECK(!update(older, p, quiet, {k->publicKey, true})); CHECK_EQ(versionOf(p), "1.1.0");   // same and older versions
    auto broken = join(test::folder(), L"b.wcupdate"); CHECK_OK(makeUpdate(release(L"1.2.0", "crash"), broken, k->privateKey)); auto r = update(broken, p, quiet, {k->publicKey, true}); CHECK(!r); CHECK_EQ(versionOf(p), "1.1.0"); CHECK_EQ(*readFile(join(p.app, L"docs\\guide.md")), "guide 1.1.0"); CHECK(!exists(p.staged()));   // rolled back

    // Packages that were changed after signing: one byte, another file added, a file replaced, the signature removed.
    auto bytes = *readFile(pack); auto bad = [&](const std::wstring& f) { CHECK_OK(writeFileAtomic(join(test::folder(), L"x.txt"), "")); bool refused = !unpackUpdate(f, k->publicKey, join(test::folder(), L"out")); bool clean = !exists(join(test::folder(), L"out")); return refused && clean; };
    for (size_t at : {bytes.size() / 7, bytes.size() / 2, bytes.size() - 400}) { auto b = bytes; b[at] ^= 1; auto f = join(test::folder(), L"flip.wcupdate"); CHECK_OK(writeFileAtomic(f, b)); CHECK(bad(f)); }
    auto repack = [&](auto change) { auto d = join(test::folder(), L"re"); (void)removeTree(d); auto m2 = unpackUpdate(pack, k->publicKey, d); CHECK(m2.has_value()); change(d); std::vector<std::wstring> items; listFolder(d, [&](const DirEntry& e) { items.push_back(join(d, e.name)); return true; }); files::CopyProgress pr; std::atomic<bool> stop{false}; auto z = join(test::folder(), L"re.zip"); DeleteFileW(z.c_str()); CHECK(files::createArchive(z, items, pr, stop).ok()); return z; };
    CHECK(!bad(repack([](const std::wstring&) {})) ); (void)removeTree(join(test::folder(), L"out"));
    CHECK(bad(repack([](const std::wstring& d) { (void)writeFileAtomic(join(d, L"extra.dll"), "x"); }))); CHECK(bad(repack([](const std::wstring& d) { (void)writeFileAtomic(join(d, L"docs\\guide.md"), "guide 6.6.6"); }))); CHECK(bad(repack([](const std::wstring& d) { DeleteFileW(join(d, kSignature).c_str()); }))); CHECK(bad(repack([](const std::wstring& d) { DeleteFileW(join(d, L"wincore-cli.exe").c_str()); })));
    CHECK(bad(repack([&](const std::wstring& d) { auto t = *readFile(join(d, kManifest)); t.replace(t.find("1.1.0"), 5, "9.9.9"); (void)writeFileAtomic(join(d, kManifest), t); })));
    CHECK(uninstall(p, false, quiet).has_value()); RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\WinCoreTests");
}
TEST(hub_crash_limit) { hub::CrashLimit c; CHECK(c.mayRestart(1000)); CHECK(c.mayRestart(2000)); CHECK(!c.mayRestart(3000)); hub::CrashLimit d; CHECK(d.mayRestart(1000)); CHECK(d.mayRestart(200000)); CHECK(d.mayRestart(400000)); CHECK(!d.mayRestart(410000)); d.forget(); CHECK(d.mayRestart(420000)); }
TEST(hub_bad_starts) { hub::startWentWell(); CHECK_EQ(hub::beginStart(), 0); CHECK_EQ(hub::beginStart(), 1); CHECK_EQ(hub::beginStart(), 2); CHECK_EQ(hub::beginStart(), hub::kBadStarts); hub::startWentWell(); CHECK_EQ(hub::beginStart(), 0); (void)writeFileAtomic(join(dataDir(), L"starts.json"), "junk"); CHECK_EQ(hub::beginStart(), 0); hub::startWentWell(); }
TEST(hub_supervisor) {
    using S = hub::Supervisor::State; Handle ev(CreateEventW(nullptr, FALSE, FALSE, nullptr)); std::vector<hub::Part> parts{{L"good", exePath(), {L"--wait"}, L"bar.enabled"}, {L"bad", exePath(), {L"--fail"}, L"search.enabled"}, {L"ends", exePath(), {L"version"}, L"general.startWithWindows"}};
    { hub::Supervisor s(parts, [&] { SetEvent(ev.get()); }); auto c = Config::load(); s.apply(c); CHECK(s.state(L"good") == S::Off);
      CHECK_OK(Config::update([](Json& j) { j.setPath(L"bar.enabled", true); j.setPath(L"search.enabled", true); j.setPath(L"general.startWithWindows", true); })); s.apply(Config::load()); CHECK(s.state(L"good") == S::Running); s.apply(Config::load());
      for (int i = 0; i < 100 && (s.state(L"bad") != S::GaveUp || s.state(L"ends") != S::Closed); ++i) { WaitForSingleObject(ev.get(), 100); s.check(); }
      CHECK(s.state(L"bad") == S::GaveUp); CHECK(s.state(L"ends") == S::Closed); CHECK(s.state(L"good") == S::Running);   // one part failing does not touch the others
      s.retry(L"bad"); CHECK(s.state(L"bad") == S::Running); Handle taken = claimProgram(L"good2"); CHECK(programRunning(L"good2")); CHECK(!claimProgram(L"good2")); s.stopAll(100); CHECK(s.state(L"good") == S::Off); }
    Handle mine = claimProgram(L"else"); hub::Supervisor t({{L"else", exePath(), {L"--wait"}, L"bar.enabled"}}, [] {}); t.apply(Config::load()); CHECK(t.state(L"else") == S::Elsewhere); CHECK(t.anyElsewhere()); CHECK_OK(Config::reset());
}
TEST(hub_restore_and_report) {
    CHECK_OK(Config::set(L"bar.enabled", true)); CHECK_OK(journal::setRegistry(L"bar", L"Software\\WinCoreTests", L"bar", journal::RegValue::text(L"1"))); CHECK_OK(journal::setRegistry(L"startup", L"Software\\WinCoreTests", L"other", journal::RegValue::text(L"1")));
    auto r = hub::restoreDesktop(); CHECK(!r.done.empty()); CHECK(!Config::load().on(L"bar.enabled")); CHECK(journal::pending(L"bar").empty()); CHECK_EQ(journal::pending(L"startup").size(), 1u); CHECK(!journal::readRegistry(HKEY_CURRENT_USER, L"Software\\WinCoreTests", L"bar"));   // only what belongs to the desktop
    (void)journal::undo(); RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\WinCoreTests"); for (auto& c : hub::compatibility()) if (c.what == L"Windows version") CHECK(c.ok);
    wchar_t u[300], pc[300]; DWORD n = 300; GetUserNameW(u, &n); n = 300; GetComputerNameW(pc, &n); wchar_t home[300]; GetEnvironmentVariableW(L"USERPROFILE", home, 300); CHECK_OK(Config::update([&](Json& j) { j.setPath(L"general.note", std::wstring(home) + L"\\x"); Json a = Json::array(); a.push(L"D:\\Secret plans"); j.setPath(L"files.tabs", a); }));
    auto t = lower(hub::report()); CHECK(t.find(L"wincore") != t.npos); CHECK(t.find(L"settings") != t.npos); CHECK(t.find(L"secret plans") == t.npos); CHECK(t.find(lower(home)) == t.npos); CHECK(t.find(L"\\" + lower(u) + L"\\") == t.npos); CHECK(t.find(lower(pc)) == t.npos);
    CHECK_EQ(hub::withoutNames(std::wstring(home) + L"\\a and " + u + L"!"), L"%USERPROFILE%\\a and <user>!"); CHECK_OK(Config::reset());
}
TEST(setup_copy_deletes_itself) {
    auto count = [] { wchar_t t[MAX_PATH + 1]; GetTempPathW(MAX_PATH + 1, t); int n = 0; listFolder(t, [&](const DirEntry& d) { n += istarts(d.name, L"wincore-setup-"); return true; }); return n; };
    int before = count(); CHECK_OK(runFromCopy({L"version"}, false)); CHECK_EQ(count(), before + 1); for (int i = 0; i < 200 && count() > before; ++i) Sleep(50); CHECK_EQ(count(), before);
}
TEST(setup_removes_only_its_own_settings) {   // somebody may have pointed WINCORE_DATA_DIR at a folder with other things in it
    auto p = places(); CHECK_OK(install(release(L"1.0.0"), p, quiet)); CHECK_OK(Config::set(L"bar.size", 50)); auto mine = join(dataDir(), L"thesis.docx"), folder = join(dataDir(), L"Photos"); CHECK_OK(writeFileAtomic(mine, "mine")); CHECK_OK(makeFolders(folder)); CHECK_OK(writeFileAtomic(join(folder, L"a.jpg"), "mine"));
    auto theme = join(dataDir(), L"themes\\x.json"); CHECK_OK(makeFolders(parentOf(theme))); CHECK_OK(writeFileAtomic(theme, "{}")); auto half = join(dataDir(), L"settings.json.12.34.tmp"); CHECK_OK(writeFileAtomic(half, "x")); auto r = uninstall(p, true, quiet); REQUIRE(r); CHECK(!exists(half)); CHECK(exists(mine)); CHECK(exists(join(folder, L"a.jpg"))); CHECK(!exists(Config::file())); CHECK(!exists(theme)); CHECK(!exists(join(dataDir(), L"backups")));
    DeleteFileW(mine.c_str()); (void)removeTree(folder); (void)makeFolders(dataDir()); CHECK_OK(Config::reset()); RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\WinCoreTests");
}
TEST(setup_ignores_planted_libraries) {   // a download folder can hold a file with the name of a Windows library
    auto f = test::folder(), exe = join(f, L"wincore-planted.exe"); CHECK_OK(writeFileAtomic(exe, *readFile(exePath()))); for (auto n : {L"dwmapi.dll", L"uxtheme.dll", L"wtsapi32.dll"}) CHECK_OK(writeFileAtomic(join(f, n), "not a library"));
    auto p = runProgram(exe, {L"version"}, CREATE_NO_WINDOW); REQUIRE(p); DWORD code = 99; if (WaitForSingleObject(p->get(), 5000) != WAIT_OBJECT_0) TerminateProcess(p->get(), 98); WaitForSingleObject(p->get(), 2000); GetExitCodeProcess(p->get(), &code); CHECK_EQ(code, 0u);
}
