// Windows headers, error type and the small RAII wrappers every module uses.
#pragma once
#include <windows.h>
#include <objbase.h>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace wc {

struct Error {
    DWORD code = 0;
    std::wstring what;
    std::wstring text() const;  // "what: Windows' own message (code)"
};
template <class T> using Result = std::expected<T, Error>;
using Status = std::expected<void, Error>;

// The literal overload reads GetLastError() before anything else can change it.
inline std::unexpected<Error> fail(const wchar_t* what, DWORD code = GetLastError()) { return std::unexpected(Error{code, what}); }
inline std::unexpected<Error> failWith(std::wstring what, DWORD code = 0) { return std::unexpected(Error{code, std::move(what)}); }
std::wstring windowsMessage(DWORD code);

template <auto Close, class T = HANDLE> class Unique {
    T h_{};
public:
    Unique() = default;
    explicit Unique(T h) : h_(h) {}
    Unique(Unique&& o) noexcept : h_(std::exchange(o.h_, T{})) {}
    Unique& operator=(Unique&& o) noexcept { if (this != &o) { reset(); h_ = std::exchange(o.h_, T{}); } return *this; }
    Unique(const Unique&) = delete;
    Unique& operator=(const Unique&) = delete;
    ~Unique() { reset(); }
    void reset(T h = T{}) { if (valid()) Close(h_); h_ = h; }
    T get() const { return h_; }
    T release() { return std::exchange(h_, T{}); }
    T* put() { reset(); return &h_; }
    bool valid() const { return h_ && (void*)h_ != (void*)INVALID_HANDLE_VALUE; }
    explicit operator bool() const { return valid(); }
};
inline void freeLocal(void* p) { LocalFree(p); }
inline void freeCom(PWSTR p) { CoTaskMemFree(p); }
using Handle     = Unique<CloseHandle>;
using FindHandle = Unique<FindClose>;
using Key        = Unique<RegCloseKey, HKEY>;
using Icon       = Unique<DestroyIcon, HICON>;
using LocalMem   = Unique<freeLocal, void*>;
using ComMem     = Unique<freeCom, PWSTR>;

// Runs code when a scope ends, however it ends.
template <class F> class ScopeExit {
    F f_; bool on_ = true;
public:
    explicit ScopeExit(F f) : f_(std::move(f)) {}
    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
    ~ScopeExit() { if (on_) f_(); }
    void cancel() { on_ = false; }
};

// Holds a named lock shared by every WinCore program of this user session.
class NamedLock {
    Handle m_; bool held_ = false;
public:
    NamedLock(const std::wstring& name, DWORD timeoutMs);
    ~NamedLock();
    NamedLock(const NamedLock&) = delete;
    NamedLock& operator=(const NamedLock&) = delete;
    bool held() const { return held_; }
};

}  // namespace wc
