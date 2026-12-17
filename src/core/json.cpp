#include "json.h"
#include "text.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
namespace wc {
static const Json kNull;
static const Json::Array kNoItems;
static const Json::Object kNoMembers;

int Json::integer(int d) const {
    double n = number(d);
    return std::isfinite(n) ? (int)std::lround(std::clamp(n, -2147483647.0, 2147483647.0)) : d;
}
const Json::Array& Json::items() const { auto* p = std::get_if<Array>(&v_); return p ? *p : kNoItems; }
const Json::Object& Json::members() const { auto* p = std::get_if<Object>(&v_); return p ? *p : kNoMembers; }
Json::Array& Json::items() { if (!isArray()) v_ = Array{}; return std::get<Array>(v_); }
Json::Object& Json::members() { if (!isObject()) v_ = Object{}; return std::get<Object>(v_); }
const Json& Json::operator[](std::wstring_view k) const { for (auto& [n, v] : members()) if (n == k) return v; return kNull; }
Json& Json::at(std::wstring_view k) {
    auto& m = members();
    for (auto& [n, v] : m) if (n == k) return v;
    return m.emplace_back(std::wstring(k), Json()).second;
}
Json& Json::set(std::wstring_view k, Json v) { Json& s = at(k); s = std::move(v); return s; }
void Json::erase(std::wstring_view k) { if (isObject()) std::erase_if(members(), [&](auto& p) { return p.first == k; }); }
const Json& Json::path(std::wstring_view d) const {
    const Json* j = this;
    for (auto& part : split(d, L'.')) j = &(*j)[part];
    return *j;
}
void Json::setPath(std::wstring_view d, Json value) {
    Json* j = this;
    for (auto& part : split(d, L'.')) j = &j->at(part);
    *j = std::move(value);
}

static void quote(std::string& out, std::wstring_view s) {
    out += '"';
    for (char c : utf8(s)) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: if ((unsigned char)c < 0x20) out += std::format("\\u{:04x}", (int)c); else out += c;
        }
    }
    out += '"';
}
void Json::write(std::string& out, bool pretty, int depth) const {
    auto line = [&](int d) { if (pretty) { out += '\n'; out.append((size_t)d * 2, ' '); } };
    if (isNull()) out += "null";
    else if (isBool()) out += boolean() ? "true" : "false";
    else if (isNumber()) {
        double n = number();
        if (!std::isfinite(n)) out += "null";
        else if (n == std::floor(n) && std::fabs(n) < 9e15) out += std::to_string((int64_t)n);
        else out += std::format("{}", n);
    }
    else if (isString()) quote(out, std::get<std::wstring>(v_));
    else if (isArray()) {
        out += '['; bool first = true;
        for (auto& i : items()) { if (!first) out += ','; first = false; line(depth + 1); i.write(out, pretty, depth + 1); }
        if (!first) line(depth);
        out += ']';
    } else {
        out += '{'; bool first = true;
        for (auto& [k, v] : members()) { if (!first) out += ','; first = false; line(depth + 1); quote(out, k); out += pretty ? ": " : ":"; v.write(out, pretty, depth + 1); }
        if (!first) line(depth);
        out += '}';
    }
}
std::string Json::dump(bool pretty) const { std::string s; write(s, pretty, 0); if (pretty) s += '\n'; return s; }

namespace {
struct Parser {
    std::string_view s; size_t i = 0; const wchar_t* err = nullptr;
    bool bad(const wchar_t* e) { if (!err) err = e; return false; }
    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    bool lit(std::string_view w) { if (s.substr(i, w.size()) != w) return bad(L"unexpected text"); i += w.size(); return true; }
    bool hex4(unsigned& v) {
        if (i + 4 > s.size()) return bad(L"short \\u escape");
        auto r = std::from_chars(s.data() + i, s.data() + i + 4, v, 16);
        if (r.ptr != s.data() + i + 4) return bad(L"bad \\u escape");
        i += 4; return true;
    }
    bool string(std::wstring& out) {
        ++i; std::string raw;
        auto flush = [&] { if (!raw.empty()) { out += wide(raw); raw.clear(); } };
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') { flush(); return true; }
            if ((unsigned char)c < 0x20) return bad(L"control character in text");
            if (c != '\\') { raw += c; continue; }
            if (i >= s.size()) break;
            switch (char e = s[i++]) {
                case '"': case '\\': case '/': raw += e; break;
                case 'b': raw += '\b'; break;
                case 'f': raw += '\f'; break;
                case 'n': raw += '\n'; break;
                case 'r': raw += '\r'; break;
                case 't': raw += '\t'; break;
                case 'u': { unsigned v; if (!hex4(v)) return false; flush(); out += (wchar_t)v; break; }
                default: return bad(L"unknown escape");
            }
        }
        return bad(L"text is not closed");
    }
    bool value(Json& out, int depth) {
        if (depth > 64) return bad(L"nested too deeply");
        ws();
        if (i >= s.size()) return bad(L"unexpected end");
        char c = s[i];
        if (c == '{') {
            ++i; Json::Object o; ws();
            if (i < s.size() && s[i] == '}') { ++i; out = Json(std::move(o)); return true; }
            for (;;) {
                ws(); std::wstring k; Json v;
                if (i >= s.size() || s[i] != '"') return bad(L"expected a name");
                if (!string(k)) return false;
                ws(); if (i >= s.size() || s[i++] != ':') return bad(L"expected ':'");
                if (!value(v, depth + 1)) return false;
                for (auto& m : o) if (m.first == k) return bad(L"the same name twice");
                o.emplace_back(std::move(k), std::move(v));
                ws(); if (i >= s.size()) return bad(L"unexpected end");
                if (s[i] == ',') { ++i; continue; }
                if (s[i] == '}') { ++i; out = Json(std::move(o)); return true; }
                return bad(L"expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++i; Json::Array a; ws();
            if (i < s.size() && s[i] == ']') { ++i; out = Json(std::move(a)); return true; }
            for (;;) {
                Json v; if (!value(v, depth + 1)) return false;
                a.push_back(std::move(v)); ws();
                if (i >= s.size()) return bad(L"unexpected end");
                if (s[i] == ',') { ++i; continue; }
                if (s[i] == ']') { ++i; out = Json(std::move(a)); return true; }
                return bad(L"expected ',' or ']'");
            }
        }
        if (c == '"') { std::wstring t; if (!string(t)) return false; out = Json(std::move(t)); return true; }
        if (c == 't') { out = Json(true); return lit("true"); }
        if (c == 'f') { out = Json(false); return lit("false"); }
        if (c == 'n') { out = Json(); return lit("null"); }
        if (c == '-' || (c >= '0' && c <= '9')) {
            double d = 0; auto r = std::from_chars(s.data() + i, s.data() + s.size(), d);
            if (r.ec != std::errc()) return bad(L"bad number");
            i = (size_t)(r.ptr - s.data()); out = Json(d); return true;
        }
        return bad(L"unexpected character");
    }
};
}
Result<Json> Json::parse(std::string_view t) {
    if (t.starts_with("\xEF\xBB\xBF")) t.remove_prefix(3);
    if (!validUtf8(t)) return failWith(L"not valid UTF-8 text");
    Parser p{t}; Json j;
    bool ok = p.value(j, 0);
    if (ok) { p.ws(); if (p.i != t.size()) ok = p.bad(L"extra text after the end"); }
    if (!ok) return failWith(std::format(L"{} at byte {}", p.err, p.i));
    return j;
}
}  // namespace wc
