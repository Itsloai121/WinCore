// Installing, updating, going back and removing, for the current user only and without administrator rights.
// The old version stays next to the new one until the next update, so a bad version can be taken back.
#pragma once
#include "manifest.h"
namespace wc::setup {
struct Places {                                   // tests use their own
    std::wstring app, startMenu, uninstallKey;    // uninstallKey: below HKEY_CURRENT_USER
    DWORD patience = 30000;                       // how long to wait for WinCore windows to close
    std::wstring old() const { return app + L".previous"; }
    std::wstring staged() const { return app + L".new"; }
};
Places standardPlaces();
bool installed(const Places& p);
bool runsInstalled(const Places& p);              // this program is the installed copy
using Say = std::function<void(const std::wstring&)>;

Status install(const std::wstring& from, const Places& p, const Say& say);   // from: an unpacked release
struct UpdateChoice { std::string key = updateKey(); bool checkStart = true; };   // checkStart: the new version must be able to start, or the old one comes back
Status update(const std::wstring& file, const Places& p, const Say& say, const UpdateChoice& o = {});
Status goBack(const Places& p, const Say& say);   // to the version before the last update
struct Removed { int files = 0; std::vector<std::wstring> left, notes; };   // left: files that are not WinCore's and stay
Result<Removed> uninstall(const Places& p, bool settingsToo, const Say& say);   // first undoes every change WinCore made to Windows

// Asks all WinCore programs in a folder to close and waits. Nothing is ended by force.
Status closePrograms(const std::wstring& folder, DWORD waitMs);
Status setStartWithWindows(bool on);              // through the journal, so it can be undone
bool startsWithWindows();
// Starts a copy of wincore-cli from the temp folder, because a running program cannot replace itself.
Status runFromCopy(const std::vector<std::wstring>& args, bool window);
void deleteCopyWhenDone();                        // the copy calls this last; it does nothing in any other program
}
