// Things search can find besides files: Windows settings pages, installed apps and running programs.
#pragma once
#include "core/win.h"
namespace wc::search {
struct Setting { const wchar_t* name; const wchar_t* uri; const wchar_t* words; };
const std::vector<Setting>& settings();                        // documented ms-settings: pages
std::vector<const Setting*> findSettings(std::wstring_view text, size_t max);

struct App { std::wstring name, id; };                         // id: name inside the shell's Apps folder
std::vector<App> installedApps();                              // needs COM; takes a moment, call from a worker thread
std::vector<const App*> findApps(const std::vector<App>& apps, std::wstring_view text, size_t max);
Status startApp(const std::wstring& id);

struct Program { DWORD pid; std::wstring name, path; uint64_t memory; };
std::vector<Program> runningPrograms();
// Windows itself, security software and other users' programs are refused, with the reason in the error.
Status canEnd(DWORD pid);
Status endProgram(DWORD pid);
int matchScore(std::wstring_view name, std::wstring_view lowerText);   // 0: no match
}
