// Command line for set-up, recovery and releases. It also ends single programs that need administrator rights, which is
// the only part of WinCore that ever runs as administrator: it does that one thing and is gone.
#include "core/fs.h"
#include "core/journal.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include "engine/hub/recovery.h"
#include "engine/monitor/programs.h"
#include "engine/setup/setup.h"
#include <algorithm>
#include <cstdio>
#include <format>
#include <iostream>
using namespace wc;

static constexpr wchar_t kHelp[] = LR"(WinCore {}

Help when something is wrong
  wincore-cli restore               close the bar, end Game Mode, put Windows' own settings back
  wincore-cli changes               list the changes WinCore made to Windows
  wincore-cli undo [bar|game|startup|autostart]   undo all of them, or those of one part
  wincore-cli check                 can WinCore run on this computer?
  wincore-cli report [file]         write a diagnostic report; it is never sent anywhere

Setting up (for you only, no administrator rights)
  wincore-cli install               install the release in the folder of this program
  wincore-cli verify                compare the installed files with the list of the release
  wincore-cli update <file>         install a signed update package
  wincore-cli back                  go back to the version before the last update
  wincore-cli uninstall [--settings]   remove WinCore; --settings also removes its settings
  Add --yes to skip the question.

For people who build their own version
  wincore-cli keygen <file>         make a key pair for signing updates; keep the file secret
  wincore-cli manifest <folder> <version>       write the list of files for a release
  wincore-cli pack <folder> <package> <key file>   make a signed update package
)";
static void out(const std::wstring& s) { auto t = utf8(s) + "\n"; fwrite(t.data(), 1, t.size(), stdout); fflush(stdout); }
static bool gWindow = false;   // started by a window: results appear as a message instead of text
static int finish(const Status& r, const std::wstring& good) {
    if (gWindow) MessageBoxW(nullptr, r ? good.c_str() : r.error().text().c_str(), L"WinCore", MB_SETFOREGROUND | (r ? MB_ICONINFORMATION : MB_ICONWARNING)); else out(r ? good : L"Not done: " + r.error().text());
    if (!r) logError(L"{}", r.error().text()); return r ? 0 : 1;
}
static bool sure(bool yes, const std::wstring& question) { if (yes) return true; out(question + L" Type yes to go on:"); std::string a; std::getline(std::cin, a); a = utf8(lower(trim(wide(a)))); return a == "yes" || a == "y"; }

static int run(std::vector<std::wstring> a) {
    auto flag = [&](const wchar_t* f) { auto i = std::ranges::find(a, f); if (i == a.end()) return false; a.erase(i); return true; }; auto value = [&](const wchar_t* f) -> std::wstring { auto i = std::ranges::find(a, f); if (i == a.end() || i + 1 == a.end()) return {}; auto v = *(i + 1); a.erase(i, i + 2); return v; };
    bool yes = flag(L"--yes"), settings = flag(L"--settings"), start = flag(L"--start"); gWindow = flag(L"--window"); auto waitFor = value(L"--wait"); auto cmd = a.empty() ? std::wstring{} : a[0]; auto places = setup::standardPlaces(); setup::Say say = [](const std::wstring& s) { out(L"  " + s + L"…"); };
    if (!waitFor.empty()) if (Handle p(OpenProcess(SYNCHRONIZE, FALSE, (DWORD)_wtoi(waitFor.c_str()))); p) WaitForSingleObject(p.get(), 30000);
    if (cmd == L"version") { out(std::format(L"WinCore {}", kVersion)); return 0; }
    if (cmd == L"restore") { auto r = hub::restoreDesktop(); for (auto& s : r.done) out(s); for (auto& s : r.notes) out(L"Note: " + s); return r.notes.empty() ? 0 : 1; }
    if (cmd == L"changes") { auto v = journal::pending(); for (auto& c : v) out(std::format(L"{:<10} {}", c.owner, c.description)); if (v.empty()) out(L"WinCore has not changed anything in Windows."); return 0; }
    if (cmd == L"undo") { auto u = journal::undo(a.size() > 1 ? a[1] : L""); out(std::format(L"{} put back, {} left alone because something else changed them, {} failed", u.restored, u.leftAlone, u.failed)); for (auto& n : u.notes) out(L"Note: " + n); return u.failed ? 1 : 0; }
    if (cmd == L"check") { bool ok = true; for (auto& c : hub::compatibility()) { out(std::format(L"{} {}: {}", c.ok ? L"[ok]" : L"[!!]", c.what, c.found)); ok &= c.ok; } return ok ? 0 : 1; }
    if (cmd == L"report") { auto t = hub::report(); if (a.size() < 2) { out(t); return 0; } auto f = fullPath(a[1]); return finish(writeFileAtomic(f, "\xEF\xBB\xBF" + utf8(t)), L"Report saved to " + f); }
    if (cmd == L"end" && a.size() == 3) {
        DWORD pid = (DWORD)_wtoi(a[1].c_str()); if (programs::startedAt(pid) != a[2]) return 2;   // another program has this number now
        auto r = programs::end(pid); if (!r) logWarn(L"Program {} was not ended: {}", pid, r.error().text()); return r ? 0 : 1; }
    if (cmd == L"install") { auto m = setup::load(exeFolder()); if (!m) return finish(std::unexpected(m.error()), L""); if (!sure(yes, std::format(L"Install WinCore {} in {} for you only?", m->version, places.app))) return 3; auto r = setup::install(exeFolder(), places, say); int code = finish(r, std::format(L"WinCore {} is installed. You find it in the Start menu.", m->version)); if (r && start) (void)runProgram(join(places.app, setup::kMain), {}); return code; }
    if (cmd == L"verify") { auto m = setup::load(places.app); if (!m) return finish(failWith(L"WinCore is not installed"), L""); return finish(setup::verify(places.app, *m, false), std::format(L"All {} files of version {} are unchanged.", m->files.size(), m->version)); }
    if (cmd == L"update" && a.size() == 2) {
        auto f = fullPath(a[1]); if (!yes) { auto m = setup::inspectUpdate(f, setup::updateKey()); if (!m) return finish(std::unexpected(m.error()), L""); if (!sure(false, std::format(L"The signature is good. Install version {}?", m->version))) return 3; if (setup::runsInstalled(places)) { auto r = setup::runFromCopy({L"update", f, L"--yes", L"--wait", std::to_wstring(GetCurrentProcessId())}, true); return finish(r, L"The update goes on in a new window."); } }
        auto r = setup::update(f, places, say); int code = finish(r, std::format(L"WinCore is updated to version {}.", r ? setup::load(places.app)->version : L"")); if (start) (void)runProgram(join(places.app, setup::kMain), {}); return code; }
    if (cmd == L"back") { if (!sure(yes, L"Go back to the version before the last update?")) return 3; if (setup::runsInstalled(places)) return finish(setup::runFromCopy({L"back", L"--yes", L"--wait", std::to_wstring(GetCurrentProcessId())}, true), L"This goes on in a new window."); auto r = setup::goBack(places, say); int code = finish(r, std::format(L"Version {} is back.", r ? setup::load(places.app)->version : L"")); if (start) (void)runProgram(join(places.app, setup::kMain), {}); return code; }
    if (cmd == L"uninstall") {
        if (!sure(yes, settings ? L"Remove WinCore and its settings?" : L"Remove WinCore? Your settings are kept.")) return 3;
        if (setup::runsInstalled(places)) { std::vector<std::wstring> go{L"uninstall", L"--yes", L"--wait", std::to_wstring(GetCurrentProcessId())}; if (settings) go.push_back(L"--settings"); if (gWindow) go.push_back(L"--window"); return finish(setup::runFromCopy(go, !gWindow && !yes), L"Removing WinCore…"); }
        auto r = setup::uninstall(places, settings, say); if (!r) return finish(std::unexpected(r.error()), L""); std::wstring t = std::format(L"WinCore is removed ({} files). Everything it changed in Windows is put back.", r->files); if (!settings) t += L"\nYour settings are still in " + dataDir(); for (auto& n : r->notes) t += L"\nNote: " + n; for (auto& n : r->left) t += L"\nNot from WinCore, so it stays: " + n; return finish({}, t); }
    if (cmd == L"keygen" && a.size() == 2) { auto f = fullPath(a[1]); if (exists(f)) return finish(failWith(L"This file already exists. Nothing was changed"), L""); auto k = makeKeyPair(); if (!k) return finish(std::unexpected(k.error()), L""); return finish(writeFileAtomic(f, k->privateKey), std::format(L"The secret key is in {}. Never share or publish it, and keep a copy in a safe place.\nBuild WinCore with this public key:\n  cmake -B build -DWINCORE_UPDATE_KEY={}\nFingerprint: {}", f, wide(k->publicKey), setup::fingerprint(k->publicKey))); }
    if (cmd == L"manifest" && a.size() == 3) { auto f = fullPath(a[1]); auto m = setup::describe(f, a[2]); if (!m) return finish(std::unexpected(m.error()), L""); return finish(writeFileAtomic(join(f, setup::kManifest), setup::write(*m)), std::format(L"{} files listed", m->files.size())); }
    if (cmd == L"pack" && a.size() == 4) { auto k = readFile(fullPath(a[3]), 4096); if (!k) return finish(std::unexpected(k.error()), L""); return finish(setup::makeUpdate(fullPath(a[1]), fullPath(a[2]), utf8(trim(wide(*k)))), L"Package written to " + fullPath(a[2])); }
    out(std::vformat(kHelp, std::make_wformat_args(kVersion))); return cmd.empty() || cmd == L"help" || cmd == L"--help" ? 0 : 1;
}
int wmain() {
    SetConsoleOutputCP(CP_UTF8); if (!startProgram(L"cli", {true})) { out(L"WinCore does not run on this version of Windows."); return 1; }
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1; int r = run(commandArgs()); CoUninitialize(); setup::deleteCopyWhenDone(); return r;
}
