// A tiny test runner: TEST(name) { CHECK(...); }. Each test gets its own empty folder and an isolated data folder.
#pragma once
#include "core/fs.h"
#include "core/text.h"
#include <format>
#include <iostream>
#include <string>
#include <vector>
namespace test {
struct Case { const char* name; void (*fn)(); };
std::vector<Case>& cases();
struct Register { Register(const char* n, void (*f)()) { cases().push_back({n, f}); } };
void failed(const char* file, int line, const std::string& what);
std::wstring folder();   // empty folder for the running test
std::string show(const auto& v) {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::is_same_v<T, bool>) return v ? "true" : "false";
    else if constexpr (std::is_arithmetic_v<T>) return std::to_string(v);
    else if constexpr (std::is_convertible_v<T, std::wstring_view>) return "\"" + wc::utf8(v) + "\"";
    else if constexpr (std::is_convertible_v<T, std::string_view>) return "\"" + std::string(v) + "\"";
    else return "?";
}
}
#define TEST(n) static void test_##n(); static test::Register reg_##n(#n, test_##n); static void test_##n()
#define CHECK(x) do { if (!(x)) test::failed(__FILE__, __LINE__, #x); } while (0)
#define CHECK_EQ(a, b) do { auto a_ = (a); auto b_ = (b); if (!(a_ == b_)) test::failed(__FILE__, __LINE__, #a " is " + test::show(a_) + ", expected " + test::show(b_)); } while (0)
#define CHECK_OK(x) do { auto r_ = (x); if (!r_) test::failed(__FILE__, __LINE__, #x ": " + wc::utf8(r_.error().text())); } while (0)
// Stops the test when later lines would make no sense.
#define REQUIRE(x) do { if (!(x)) { test::failed(__FILE__, __LINE__, #x " (stopped here)"); return; } } while (0)
