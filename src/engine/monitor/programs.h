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
// For programs that run as administrator: Windows asks for permission, then wincore-cli ends this one program and exits.
Status endAsAdministrator(HWND owner, DWORD pid);
}
