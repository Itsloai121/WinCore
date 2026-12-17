// Running programs, and ending them safely.
#pragma once
#include "core/win.h"
namespace wc::programs {
struct Program { DWORD pid; std::wstring name, path; uint64_t memory; };
std::vector<Program> running();
// Windows itself, security software and other users' programs are refused, with the reason in the error.
Status canEnd(DWORD pid);
Status end(DWORD pid);
std::wstring startedAt(DWORD pid);              // tells a program from a later one that got the same number
// For programs that run as administrator: Windows asks for permission, then Windows' own taskkill.exe ends this one program.
// No file of WinCore ever gets administrator rights: it lies in the user's folder, where malware could have changed it.
struct Command { std::wstring tool, args; };
Command endCommand(DWORD pid, const std::wstring& name);   // the name protects a new program that got the same number
Status endAsAdministrator(HWND owner, DWORD pid);
}
