// Looks for the bar: five built in, plus JSON files in <data>\themes that can be shared.
#pragma once
#include "core/config.h"
namespace wc::bar {
struct Theme {
    std::wstring name; uint32_t top = 0x15171C, bottom = 0x0E0F13; int opacity = 88;       // 30 to 100 percent
    uint32_t text = 0xF1F2F4, dim = 0xA9ADB5, accent = 0x5B9DFF, hover = 0x2A2E38, active = 0x333A49, line = 0x2A2D35;
    std::wstring shape = L"round", font, start;                                           // shape: round, square, bevel, glass. start: words on the start button
    double fontSize = 12; bool labels = false, centered = false; int size = 44, iconSize = 24; bool builtIn = false;
    bool operator==(const Theme&) const = default;
};
Json toJson(const Theme& t);
Result<Theme> fromJson(const Json& j);            // missing values become the defaults, wrong ones are refused
std::vector<Theme> themes();
Theme currentTheme(const Config& c);              // the first built-in one when the chosen theme is gone
Status applyTheme(const Theme& t);                // also sets labels, size and icons to what suits the theme
Status saveTheme(Theme t);                        // built-in names are refused
Status removeTheme(const std::wstring& name);
Result<Theme> importTheme(const std::wstring& file);
Status exportTheme(const Theme& t, const std::wstring& file);
}
