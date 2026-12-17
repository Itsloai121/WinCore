// Every change WinCore makes to Windows goes through here, so it can always be undone.
// The old value is saved to <data>\changes.json before the change is made. Undoing puts it back, unless something other
// than WinCore has changed the value since: then it is left alone and reported.
#pragma once
#include "json.h"
#include <optional>
namespace wc::journal {

struct RegValue {
    DWORD type = REG_NONE;
    std::vector<uint8_t> data;
    bool operator==(const RegValue&) const = default;
    static RegValue text(const std::wstring& s, DWORD type = REG_SZ);
    static RegValue number(DWORD n);
    std::wstring asText() const;
};
std::optional<RegValue> readRegistry(HKEY root, const std::wstring& key, const std::wstring& name);

// owner names the feature ("bar", "game", "startup", "setup"), so one feature can be undone alone.
// Registry changes are limited to the current user (HKCU).
Status setRegistry(const std::wstring& owner, const std::wstring& key, const std::wstring& name, const RegValue& value);
Status deleteRegistry(const std::wstring& owner, const std::wstring& key, const std::wstring& name);
Status moveFile(const std::wstring& owner, const std::wstring& from, const std::wstring& to);
Status setTaskbarAutoHide(const std::wstring& owner, bool on);
Status setPowerPlan(const std::wstring& owner, const GUID& plan);
Status setPriority(const std::wstring& owner, DWORD pid, DWORD priorityClass);

struct Change { int id; std::wstring owner, kind, description; Json target, before; };
std::vector<Change> pending(const std::wstring& owner = {});   // empty owner: all

struct Undone { int restored = 0, leftAlone = 0, failed = 0; std::vector<std::wstring> notes; };
Undone undo(const std::wstring& owner = {});
Undone undoOne(int id);
std::wstring file();
}
