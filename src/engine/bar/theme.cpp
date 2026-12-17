#include "theme.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "engine/files/shell.h"
#include <algorithm>
#include <format>
namespace wc::bar {
static std::vector<Theme> builtIn() {
    std::vector<Theme> v(5); v[0].name = L"Midnight";
    auto& l = v[1]; l.name = L"Light"; l.top = 0xFAFBFC; l.bottom = 0xEDEFF3; l.opacity = 94; l.text = 0x1B1C1F; l.dim = 0x5C6068; l.accent = 0x0067C0; l.hover = 0xE2E6EC; l.active = 0xD3DEEE; l.line = 0xD5D8DD;
    auto& s = v[2]; s.name = L"Windows 7 style"; s.top = 0x3B5E85; s.bottom = 0x16283F; s.opacity = 82; s.text = 0xFFFFFF; s.dim = 0xD6E2EF; s.accent = 0x9AD4FF; s.hover = 0x5A83AE; s.active = 0x4A729B; s.line = 0x9BB8D6; s.shape = L"glass"; s.size = 42; s.iconSize = 28;
    auto& o = v[3]; o.name = L"Windows 98 style"; o.top = o.bottom = 0xC0C0C0; o.opacity = 100; o.text = 0x000000; o.dim = 0x303030; o.accent = 0x000080; o.hover = 0xCACACA; o.active = 0xDCDCDC; o.line = 0x808080; o.shape = L"bevel"; o.font = L"Microsoft Sans Serif"; o.fontSize = 11.5; o.start = L"Start"; o.labels = true; o.size = 32; o.iconSize = 16;
    auto& t = v[4]; t.name = L"Terminal"; t.top = 0x0A0F0A; t.bottom = 0x050805; t.opacity = 92; t.text = 0x7CFF9B; t.dim = 0x5FBF78; t.accent = 0x7CFF9B; t.hover = 0x12301A; t.active = 0x18401F; t.line = 0x1E5A2C; t.shape = L"square"; t.font = L"Consolas"; t.start = L">_"; t.labels = true; t.size = 34; t.iconSize = 16;
    for (auto& x : v) x.builtIn = true; return v;
}
static std::wstring folder() { return join(dataDir(), L"themes"); }
static std::wstring fileOf(const std::wstring& name) { return join(folder(), name + L".json"); }
struct ColorField { const wchar_t* key; uint32_t Theme::* at; };
static constexpr ColorField kColors[] = {{L"top", &Theme::top}, {L"bottom", &Theme::bottom}, {L"text", &Theme::text}, {L"dim", &Theme::dim}, {L"accent", &Theme::accent}, {L"hover", &Theme::hover}, {L"active", &Theme::active}, {L"line", &Theme::line}};
Json toJson(const Theme& t) {
    Json j = Json::object(), c = Json::object(); j.set(L"wincoreTheme", 1); j.set(L"name", t.name); for (auto& f : kColors) c.set(f.key, std::format(L"#{:06X}", t.*f.at)); j.set(L"colors", c); j.set(L"opacity", t.opacity); j.set(L"shape", t.shape); j.set(L"font", t.font); j.set(L"fontSize", t.fontSize); j.set(L"start", t.start);
    j.set(L"labels", t.labels); j.set(L"centered", t.centered); j.set(L"size", t.size); j.set(L"iconSize", t.iconSize); return j;
}
Result<Theme> fromJson(const Json& j) {
    if (!j.isObject() || j[L"wincoreTheme"].integer() != 1) return failWith(L"This is not a WinCore theme file");
    Theme t; t.name = trim(j[L"name"].str()); if (auto bad = files::badName(t.name); !bad.empty() || t.name.size() > 60) return failWith(L"The theme needs a name that can also be a file name");
    for (auto& f : kColors) {
        auto& v = j[L"colors"][f.key]; if (v.isNull()) continue; auto s = v.str(); auto b = s.size() == 7 && s[0] == L'#' ? unhex(utf8(s.substr(1))) : std::nullopt;
        if (!b) return failWith(std::format(L"The colour \"{}\" must look like #1A2B3C", f.key)); t.*f.at = (uint32_t)(*b)[0] << 16 | (uint32_t)(*b)[1] << 8 | (*b)[2];
    }
    auto number = [&](const wchar_t* k, double lo, double hi, auto& out) { auto& v = j[k]; if (v.isNull()) return true; if (!v.isNumber() || v.number() < lo || v.number() > hi) return false; out = static_cast<std::decay_t<decltype(out)>>(v.number()); return true; };
    if (!number(L"opacity", 30, 100, t.opacity)) return failWith(L"The opacity must be between 30 and 100");
    if (!number(L"fontSize", 8, 20, t.fontSize) || !number(L"size", 28, 96, t.size) || !number(L"iconSize", 16, 64, t.iconSize)) return failWith(L"A size in this theme is out of range");
    if (!j[L"shape"].isNull()) t.shape = j[L"shape"].str(); static const wchar_t* shapes[] = {L"round", L"square", L"bevel", L"glass"}; if (std::ranges::none_of(shapes, [&](auto* s) { return t.shape == s; })) return failWith(L"The shape must be round, square, bevel or glass");
    t.font = j[L"font"].str().substr(0, 31); t.start = j[L"start"].str().substr(0, 12); t.labels = j[L"labels"].boolean(); t.centered = j[L"centered"].boolean(); return t;
}
static Result<Theme> readTheme(const std::wstring& file) { auto t = readFile(file, 256 << 10); if (!t) return std::unexpected(t.error()); auto j = Json::parse(*t); if (!j) return std::unexpected(j.error()); return fromJson(*j); }
std::vector<Theme> themes() {
    auto v = builtIn(); std::vector<Theme> own;
    listFolder(folder(), [&](const DirEntry& d) { if (d.folder() || extOf(d.name) != L"json") return true; if (auto t = readTheme(join(folder(), d.name))) own.push_back(std::move(*t)); else logWarn(L"Theme {} is left out: {}", d.name, t.error().text()); return own.size() < 200; });
    std::ranges::sort(own, [](auto& a, auto& b) { return lower(a.name) < lower(b.name); }); for (auto& t : own) if (std::ranges::none_of(v, [&](auto& x) { return iequals(x.name, t.name); })) v.push_back(std::move(t));
    return v;
}
Theme currentTheme(const Config& c) { auto all = themes(); for (auto& t : all) if (iequals(t.name, c.str(L"bar.theme"))) return t; return all[0]; }
Status applyTheme(const Theme& t) { return Config::update([&](Json& j) { j.setPath(L"bar.theme", t.name); j.setPath(L"bar.labels", t.labels); j.setPath(L"bar.centered", t.centered); j.setPath(L"bar.size", t.size); j.setPath(L"bar.iconSize", t.iconSize); }); }
Status saveTheme(Theme t) {
    t.name = trim(t.name); for (auto& b : builtIn()) if (iequals(b.name, t.name)) return failWith(L"This name belongs to a built-in theme. Choose another name");
    auto j = toJson(t); if (auto ok = fromJson(j); !ok) return std::unexpected(ok.error());
    return writeFileAtomic(fileOf(t.name), j.dump());
}
Status removeTheme(const std::wstring& name) {
    for (auto& b : builtIn()) if (iequals(b.name, name)) return failWith(L"Built-in themes cannot be removed");
    if (!files::badName(name).empty() || !DeleteFileW(fileOf(name).c_str())) return fail(L"The theme could not be removed"); return {};
}
Result<Theme> importTheme(const std::wstring& file) { auto t = readTheme(file); if (!t) return t; if (auto r = saveTheme(*t); !r) return std::unexpected(r.error()); return t; }
Status exportTheme(const Theme& t, const std::wstring& file) { return writeFileAtomic(file, toJson(t).dump()); }
}
