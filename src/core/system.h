// Windows version checks, process start-up hardening, crash handling, program launching and cryptography.
#pragma once
#include "win.h"
#include <optional>
namespace wc {
inline constexpr wchar_t kVersion[] = L"" WINCORE_VERSION;
inline constexpr DWORD kMinBuild = 17763;   // Windows 10 1809

struct WindowsInfo { DWORD major = 0, minor = 0, build = 0, revision = 0; bool server = false; std::wstring name() const; };
WindowsInfo windowsInfo();
std::optional<std::wstring> unsupportedReason(const WindowsInfo& w);   // empty when this Windows is fine
bool elevated();

// Call first in every program: blocks DLL planting, opens the log, installs the crash handler, checks the Windows version.
struct StartOptions { bool quiet = false; };
bool startProgram(const std::wstring& program, StartOptions o = {});
// Runs once when the program crashes, before it ends. Keep it short. The taskbar uses it to give screen space back.
void onCrash(void (*fn)());
std::wstring crashFolder();
// One copy of a program per user: the first caller gets a handle to keep, later ones get nothing.
Handle claimProgram(const std::wstring& name);
bool programRunning(const std::wstring& name);
UINT quitMessage();                              // every WinCore window ends its program on this message
void askToQuit(DWORD pid);                       // sends it to the windows of one program

std::wstring quoteArg(std::wstring_view arg);   // the quoting rules of CommandLineToArgvW
Result<Handle> runProgram(const std::wstring& exe, const std::vector<std::wstring>& args, DWORD flags = 0, const std::wstring& folder = {});
Status openWithShell(const std::wstring& target, const std::wstring& args = {}, const wchar_t* verb = nullptr, HWND owner = nullptr);
std::vector<std::wstring> commandArgs();        // without the program name

struct Sha256 {
    Sha256(); ~Sha256();
    Sha256(const Sha256&) = delete; Sha256& operator=(const Sha256&) = delete;
    void add(const void* data, size_t n);
    std::string finish();                       // 64 hex digits
private: void* h_ = nullptr;
};
std::string sha256(std::string_view data);
Result<std::string> sha256File(const std::wstring& path, const std::function<bool(uint64_t)>& progress = {});

// ECDSA P-256 signatures for update packages. Keys and signatures are hex text.
struct KeyPair { std::string publicKey, privateKey; };
Result<KeyPair> makeKeyPair();
Result<std::string> sign(std::string_view data, const std::string& privateKey);
bool verifySignature(std::string_view data, const std::string& signature, const std::string& publicKey);
}
