// Calculator for the search box: + - * / % ^ ( ), decimals, 0x numbers, constants and common functions.
#pragma once
#include "core/win.h"
#include <optional>
namespace wc::search {
Result<double> calculate(std::wstring_view expression);
std::wstring formatNumber(double v);
// True for text that is clearly a sum, such as "2+2" or "sqrt(9)", and not for "2026" or "my-file".
bool looksLikeMath(std::wstring_view text);
}
