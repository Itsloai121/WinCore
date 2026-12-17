// Small strict JSON reader and writer. Objects keep their order, so saved settings stay readable.
#pragma once
#include "win.h"
#include <variant>
namespace wc {
class Json {
public:
    using Array  = std::vector<Json>;
    using Object = std::vector<std::pair<std::wstring, Json>>;
    Json() = default;
    Json(bool b) : v_(b) {}
    Json(int n) : v_((double)n) {}
    Json(unsigned n) : v_((double)n) {}
    Json(int64_t n) : v_((double)n) {}
    Json(uint64_t n) : v_((double)n) {}
    Json(double n) : v_(n) {}
    Json(const wchar_t* s) : v_(std::wstring(s)) {}
    Json(std::wstring s) : v_(std::move(s)) {}
    Json(Array a) : v_(std::move(a)) {}
    Json(Object o) : v_(std::move(o)) {}
    static Json object() { return Json(Object{}); }
    static Json array() { return Json(Array{}); }

    bool isNull() const { return std::holds_alternative<std::monostate>(v_); }
    bool isBool() const { return std::holds_alternative<bool>(v_); }
    bool isNumber() const { return std::holds_alternative<double>(v_); }
    bool isString() const { return std::holds_alternative<std::wstring>(v_); }
    bool isArray() const { return std::holds_alternative<Array>(v_); }
    bool isObject() const { return std::holds_alternative<Object>(v_); }
    bool sameType(const Json& o) const { return v_.index() == o.v_.index(); }

    bool boolean(bool d = false) const { auto* p = std::get_if<bool>(&v_); return p ? *p : d; }
    double number(double d = 0) const { auto* p = std::get_if<double>(&v_); return p ? *p : d; }
    int integer(int d = 0) const;
    std::wstring str(std::wstring_view d = {}) const { auto* p = std::get_if<std::wstring>(&v_); return p ? *p : std::wstring(d); }
    const Array& items() const;
    const Object& members() const;
    Array& items();      // turns any other type into an empty list first
    Object& members();

    const Json& operator[](std::wstring_view key) const;   // missing keys read as null
    Json& at(std::wstring_view key);                       // creates when missing
    Json& set(std::wstring_view key, Json value);          // adds or replaces
    void erase(std::wstring_view key);
    void push(Json v) { items().push_back(std::move(v)); }
    const Json& path(std::wstring_view dotted) const;      // "bar.edge"
    void setPath(std::wstring_view dotted, Json value);

    bool operator==(const Json& o) const { return v_ == o.v_; }
    std::string dump(bool pretty = true) const;
    static Result<Json> parse(std::string_view utf8);
private:
    std::variant<std::monostate, bool, double, std::wstring, Array, Object> v_;
    void write(std::string& out, bool pretty, int depth) const;
};
}
