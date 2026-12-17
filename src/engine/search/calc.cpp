#include "calc.h"
#include "core/text.h"
#include <charconv>
#include <cmath>
#include <cwctype>
#include <format>
#include <numbers>
namespace wc::search {
namespace {
struct Calc {
    std::string s; size_t i = 0; int depth = 0; const wchar_t* err = nullptr;
    double bad(const wchar_t* e) { if (!err) err = e; return NAN; }
    void ws() { while (i < s.size() && s[i] == ' ') ++i; }
    bool eat(char c) { ws(); if (i < s.size() && s[i] == c) { ++i; return true; } return false; }
    double sum() {
        double v = product();
        while (!err) { if (eat('+')) v += product(); else if (eat('-')) v -= product(); else break; }
        return v;
    }
    double product() {
        double v = unary();
        while (!err) {
            if (eat('*')) v *= unary();
            else if (eat('/')) { double d = unary(); if (d == 0) return bad(L"Division by zero"); v /= d; }
            else if (i + 3 <= s.size() && s.compare(i, 3, "mod") == 0) { i += 3; double d = unary(); if (d == 0) return bad(L"Division by zero"); v = std::fmod(v, d); }
            else break;
        }
        return v;
    }
    double unary() {
        if (++depth > 200) return bad(L"Too many brackets");
        double v = eat('-') ? -unary() : eat('+') ? unary() : power();
        --depth; return v;
    }
    double power() {
        double v = postfix();
        if (eat('^')) v = std::pow(v, unary());   // right to left: 2^3^2 = 512
        return v;
    }
    double postfix() {
        double v = atom();
        for (;;) {
            ws();
            if (i < s.size() && s[i] == '%') { ++i; v /= 100; }
            else if (i < s.size() && s[i] == '!') { ++i; if (v < 0 || v > 170 || v != std::floor(v)) return bad(L"Factorial needs a whole number up to 170"); v = std::round(std::tgamma(v + 1)); }
            else return v;
        }
    }
    double atom() {
        ws();
        if (i >= s.size()) return bad(L"The sum is not finished");
        if (eat('(')) { double v = sum(); if (!err && !eat(')')) return bad(L"A bracket is not closed"); return v; }
        if (s.compare(i, 2, "0x") == 0) {
            uint64_t n = 0; auto r = std::from_chars(s.data() + i + 2, s.data() + s.size(), n, 16);
            if (r.ec != std::errc()) return bad(L"Not a number");
            i = (size_t)(r.ptr - s.data()); return (double)n;
        }
        if ((s[i] >= '0' && s[i] <= '9') || s[i] == '.') {
            double v = 0; auto r = std::from_chars(s.data() + i, s.data() + s.size(), v);
            if (r.ec != std::errc()) return bad(L"Not a number");
            i = (size_t)(r.ptr - s.data()); return v;
        }
        std::string name;
        while (i < s.size() && ((s[i] >= 'a' && s[i] <= 'z') || (!name.empty() && s[i] >= '0' && s[i] <= '9'))) name += s[i++];
        if (name == "pi") return std::numbers::pi;
        if (name == "e") return std::numbers::e;
        static const std::pair<const char*, double (*)(double)> fns[] = {
            {"sqrt", [](double x) { return std::sqrt(x); }}, {"abs", [](double x) { return std::fabs(x); }}, {"round", [](double x) { return std::round(x); }},
            {"floor", [](double x) { return std::floor(x); }}, {"ceil", [](double x) { return std::ceil(x); }}, {"ln", [](double x) { return std::log(x); }},
            {"log", [](double x) { return std::log10(x); }}, {"sin", [](double x) { return std::sin(x); }}, {"cos", [](double x) { return std::cos(x); }},
            {"tan", [](double x) { return std::tan(x); }}, {"asin", [](double x) { return std::asin(x); }}, {"acos", [](double x) { return std::acos(x); }}, {"atan", [](double x) { return std::atan(x); }}};
        for (auto& [n, f] : fns)
            if (name == n) { if (!eat('(')) return bad(L"Put the number in brackets"); double v = sum(); if (!err && !eat(')')) return bad(L"A bracket is not closed"); return f(v); }
        return bad(L"Not a sum");
    }
};
}
Result<double> calculate(std::wstring_view e) {
    std::string s;
    for (wchar_t c : lower(trim(e))) {
        if (c == L'×' || c == L'·') c = L'*';
        if (c == L'÷') c = L'/';
        if (c == L'−' || c == L'–') c = L'-';
        if (c == L'π') { s += "pi"; continue; }
        if (c > 126) return failWith(L"Not a sum");
        s += iswspace(c) ? ' ' : (char)c;
    }
    if (s.size() > 500) return failWith(L"Too long");
    // 1,234,567 -> 1234567. Other commas are refused instead of guessed.
    for (size_t i = 0; i < s.size(); ++i) if (s[i] == ',') {
        auto digit = [&](size_t k) { return k < s.size() && s[k] >= '0' && s[k] <= '9'; };
        if (!i || !digit(i - 1) || !digit(i + 1) || !digit(i + 2) || !digit(i + 3) || digit(i + 4)) return failWith(L"Use a point for decimals");
        s.erase(i--, 1);
    }
    Calc c{s};
    double v = c.sum(); c.ws();
    if (!c.err && c.i != c.s.size()) c.err = L"Not a sum";
    if (c.err) return failWith(c.err);
    if (!std::isfinite(v)) return failWith(L"No result for this sum");
    return v;
}
std::wstring formatNumber(double v) {
    if (v == 0) return L"0";
    if (std::fabs(v) < 1e15 && std::fabs(v) >= 1e-6) {
        double r = std::stod(std::format("{:.12g}", v));   // hides 0.1+0.2 = 0.30000000000000004
        return std::format(L"{}", r == std::floor(r) ? std::format(L"{:.0f}", r) : std::format(L"{}", r));
    }
    return std::format(L"{:.10g}", v);
}
bool looksLikeMath(std::wstring_view in) {
    std::wstring t = lower(trim(in));
    bool digit = t.find_first_of(L"0123456789π") != std::wstring::npos || t.find(L"pi") != std::wstring::npos;
    size_t op = t.find_first_of(L"+-*/^%!(×÷−", 1);
    return digit && op != std::wstring::npos && calculate(t).has_value();
}
}
