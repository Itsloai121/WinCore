#pragma once
#include "win.h"
#include <optional>
namespace wc {
std::string  utf8(std::wstring_view s);
std::wstring wide(std::string_view s);              // bad bytes become U+FFFD
bool         validUtf8(std::string_view s);
std::wstring lower(std::wstring_view s);            // language-neutral
bool         iequals(std::wstring_view a, std::wstring_view b);   // the comparison Windows uses for file names
bool         istarts(std::wstring_view s, std::wstring_view prefix);
std::wstring trim(std::wstring_view s);
std::vector<std::wstring> split(std::wstring_view s, wchar_t sep, bool keepEmpty = false);
std::wstring formatBytes(uint64_t bytes);           // 1.50 GB
std::wstring formatCount(uint64_t n);               // 1,234,567
std::wstring formatTime(const FILETIME& ft);        // local date and time in the user's format
std::optional<uint64_t> parseSize(std::wstring_view s);   // "10mb" -> 10485760
std::string  hex(const void* data, size_t n);
std::optional<std::vector<uint8_t>> unhex(std::string_view s);
std::wstring guidText(const GUID& g);
std::optional<GUID> parseGuid(const std::wstring& s);
}
