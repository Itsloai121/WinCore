#include "text.h"
#include <objbase.h>
#include <cwctype>
#include <format>
namespace wc {

std::wstring windowsMessage(DWORD code) {
    PWSTR p = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                             reinterpret_cast<PWSTR>(&p), 0, nullptr);
    LocalMem hold(p);
    return n ? trim(std::wstring_view(p, n)) : std::format(L"error {}", code);
}
std::wstring Error::text() const {
    if (!code) return what;
    return std::format(L"{}: {} ({})", what, windowsMessage(code), code < 0x10000 ? std::to_wstring(code) : std::format(L"0x{:08X}", code));
}

NamedLock::NamedLock(const std::wstring& name, DWORD timeoutMs) : m_(CreateMutexW(nullptr, FALSE, name.c_str())) {
    if (!m_) return;
    DWORD r = WaitForSingleObject(m_.get(), timeoutMs);
    held_ = r == WAIT_OBJECT_0 || r == WAIT_ABANDONED;   // abandoned: the previous owner crashed, the lock is ours
}
NamedLock::~NamedLock() { if (held_) ReleaseMutex(m_.get()); }

std::string utf8(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r((size_t)n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n, nullptr, nullptr);
    return r;
}
std::wstring wide(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring r((size_t)n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n);
    return r;
}
bool validUtf8(std::string_view s) {
    return s.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0) > 0;
}
std::wstring lower(std::wstring_view s) {
    if (s.empty()) return {};
    std::wstring r(s.size(), 0);
    int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.data(), (int)s.size(), r.data(), (int)r.size(), nullptr, nullptr, 0);
    if (n != (int)s.size()) return std::wstring(s);
    return r;
}
bool iequals(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() && (a.empty() || CompareStringOrdinal(a.data(), (int)a.size(), b.data(), (int)b.size(), TRUE) == CSTR_EQUAL);
}
bool istarts(std::wstring_view s, std::wstring_view p) { return s.size() >= p.size() && iequals(s.substr(0, p.size()), p); }
std::wstring trim(std::wstring_view s) {
    while (!s.empty() && iswspace(s.front())) s.remove_prefix(1);
    while (!s.empty() && iswspace(s.back())) s.remove_suffix(1);
    return std::wstring(s);
}
std::vector<std::wstring> split(std::wstring_view s, wchar_t sep, bool keepEmpty) {
    std::vector<std::wstring> out;
    for (size_t i = 0; i <= s.size();) {
        size_t j = s.find(sep, i);
        if (j == std::wstring_view::npos) j = s.size();
        if (j > i || keepEmpty) out.emplace_back(s.substr(i, j - i));
        i = j + 1;
    }
    return out;
}
std::wstring formatBytes(uint64_t b) {
    static const wchar_t* u[] = {L"B", L"KB", L"MB", L"GB", L"TB", L"PB"};
    double v = (double)b; int i = 0;
    while (v >= 999.5 && i < 5) { v /= 1024; ++i; }
    if (i == 0) return std::format(L"{} B", b);
    return v < 9.995 ? std::format(L"{:.2f} {}", v, u[i]) : v < 99.95 ? std::format(L"{:.1f} {}", v, u[i]) : std::format(L"{:.0f} {}", v, u[i]);
}
std::wstring formatCount(uint64_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, 1, L',');
    return s;
}
std::wstring formatTime(const FILETIME& ft) {
    SYSTEMTIME u, l; wchar_t d[64]{}, t[64]{};
    if (!(ft.dwLowDateTime | ft.dwHighDateTime) || !FileTimeToSystemTime(&ft, &u) || !SystemTimeToTzSpecificLocalTimeEx(nullptr, &u, &l)) return {};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &l, nullptr, d, 64, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &l, nullptr, t, 64);
    return std::wstring(d) + L"  " + t;
}
std::optional<uint64_t> parseSize(std::wstring_view in) {
    std::wstring s = lower(trim(in));
    size_t i = 0; double v = 0, frac = 0.1; bool any = false, dot = false;
    for (; i < s.size(); ++i) {
        if (s[i] >= L'0' && s[i] <= L'9') { any = true; if (dot) { v += (s[i] - L'0') * frac; frac /= 10; } else v = v * 10 + (s[i] - L'0'); }
        else if (s[i] == L'.' && !dot) dot = true;
        else break;
    }
    if (!any) return {};
    std::wstring u = trim(s.substr(i));
    static const std::pair<const wchar_t*, int> units[] = {{L"", 0}, {L"b", 0}, {L"k", 1}, {L"kb", 1}, {L"m", 2}, {L"mb", 2}, {L"g", 3}, {L"gb", 3}, {L"t", 4}, {L"tb", 4}};
    for (auto& [n, p] : units)
        if (u == n) { for (int k = 0; k < p; ++k) v *= 1024; if (v >= 1.8e19) return {}; return (uint64_t)v; }
    return {};
}
std::string hex(const void* d, size_t n) {
    static const char* h = "0123456789abcdef"; std::string r; r.reserve(n * 2);
    for (auto* p = static_cast<const uint8_t*>(d); n--; ++p) { r += h[*p >> 4]; r += h[*p & 15]; }
    return r;
}
std::optional<std::vector<uint8_t>> unhex(std::string_view s) {
    if (s.size() % 2) return {};
    auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::vector<uint8_t> r; r.reserve(s.size() / 2);
    for (size_t i = 0; i < s.size(); i += 2) { int a = v(s[i]), b = v(s[i + 1]); if (a < 0 || b < 0) return {}; r.push_back(uint8_t(a << 4 | b)); }
    return r;
}
std::wstring guidText(const GUID& g) { wchar_t b[40]; StringFromGUID2(g, b, 40); return b; }
std::optional<GUID> parseGuid(const std::wstring& s) { GUID g; if (FAILED(CLSIDFromString(s.c_str(), &g))) return {}; return g; }

}  // namespace wc
