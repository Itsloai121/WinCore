// One log file per program in <data>\logs, kept under 1 MB in total. Nothing is ever sent anywhere.
#pragma once
#include "win.h"
#include <format>
namespace wc {
void logOpen(const std::wstring& program);   // "search" -> logs\search.log
void logLine(const wchar_t* level, const std::wstring& text);
std::wstring logFolder();
template <class... A> void logInfo(std::wformat_string<A...> f, A&&... a) { logLine(L"info ", std::format(f, std::forward<A>(a)...)); }
template <class... A> void logWarn(std::wformat_string<A...> f, A&&... a) { logLine(L"warn ", std::format(f, std::forward<A>(a)...)); }
template <class... A> void logError(std::wformat_string<A...> f, A&&... a) { logLine(L"ERROR", std::format(f, std::forward<A>(a)...)); }
}
