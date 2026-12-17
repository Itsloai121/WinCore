// Settings shared by every program: <data>\settings.json.
// Saving is all-or-nothing, keeps dated backups, and a damaged file falls back to the newest good backup.
#pragma once
#include "json.h"
namespace wc {
class Config {
public:
    static const Json& defaults();
    static Config load();                       // never fails: file, else newest good backup, else defaults
    // Re-reads the file under a lock shared by all programs, lets fn change it, checks it, saves, tells the others.
    static Status update(const std::function<void(Json&)>& fn);
    static Status set(std::wstring_view path, Json value) { return update([&](Json& j) { j.setPath(path, value); }); }
    static Status reset();                      // back to defaults; the old file becomes a backup
    static std::vector<std::wstring> backups(); // newest first
    static Status restoreBackup(const std::wstring& file);
    static std::wstring file();
    // Unknown names are kept. Wrong types and out-of-range numbers become the default. Returns how many were fixed.
    static int repair(Json& j);

    bool on(std::wstring_view path) const { return root_.path(path).boolean(); }
    int num(std::wstring_view path) const { return root_.path(path).integer(); }
    std::wstring str(std::wstring_view path) const { return root_.path(path).str(); }
    std::vector<std::wstring> list(std::wstring_view path) const;
    const Json& root() const { return root_; }
    const std::wstring& note() const { return note_; }   // says what was recovered, empty when all was well
private:
    Json root_; std::wstring note_;
};
UINT settingsChangedMessage();   // broadcast to top-level windows after every save
std::wstring sessionName(std::wstring_view what);   // names for locks, unique per data folder
}
