#include "query.h"
#include "core/fs.h"
#include "core/text.h"
#include <algorithm>
namespace wc::search {
static constexpr uint64_t kDay = 864000000000ull;

static const std::pair<const wchar_t*, const char*> kTypes[] = {
    {L"image", "jpg jpeg png gif bmp webp tif tiff svg heic heif avif ico raw cr2 nef dng psd"},
    {L"video", "mp4 mkv avi mov wmv webm m4v mpg mpeg flv ts"},
    {L"audio", "mp3 wav flac aac ogg m4a wma opus mid"},
    {L"document", "pdf doc docx odt rtf txt md xls xlsx ods csv ppt pptx odp epub pages numbers key tex"},
    {L"archive", "zip 7z rar tar gz xz bz2 zst cab iso"},
    {L"program", "exe msi msix lnk bat cmd ps1 appref-ms"}};

static uint64_t ticks(const FILETIME& f) { return (uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime; }
static uint64_t localMidnight(SYSTEMTIME l) {
    l.wHour = l.wMinute = l.wSecond = l.wMilliseconds = 0;
    SYSTEMTIME u; FILETIME f;
    return TzSpecificLocalTimeToSystemTimeEx(nullptr, &l, &u) && SystemTimeToFileTime(&u, &f) ? ticks(f) : 0;
}
static bool parseDate(std::wstring v, const SYSTEMTIME& now, uint64_t& from, uint64_t& to) {
    uint64_t today = localMidnight(now);
    if (v == L"today") { from = today; return true; }
    if (v == L"yesterday") { from = today - kDay; to = today; return true; }
    if (v == L"week") { from = today - 6 * kDay; return true; }
    if (v == L"month") { from = today - 29 * kDay; return true; }
    if (v == L"year") { from = today - 364 * kDay; return true; }
    wchar_t op = 0;
    if (!v.empty() && (v[0] == L'>' || v[0] == L'<')) { op = v[0]; v.erase(0, 1); }
    auto p = split(v, L'-');
    if (p.size() != 3 || p[0].size() != 4 || !std::ranges::all_of(p, [](auto& s) { return std::ranges::all_of(s, [](wchar_t c) { return c >= L'0' && c <= L'9'; }) && s.size() <= 4; })) return false;
    SYSTEMTIME d{}; d.wYear = (WORD)_wtoi(p[0].c_str()); d.wMonth = (WORD)_wtoi(p[1].c_str()); d.wDay = (WORD)_wtoi(p[2].c_str());
    uint64_t day = localMidnight(d);
    if (!day) return false;
    if (op == L'>') from = day + kDay; else if (op == L'<') to = day; else { from = day; to = day + kDay; }
    return true;
}
static bool parseSizeRange(std::wstring_view v, Query& q) {
    wchar_t op = 0;
    if (!v.empty() && (v[0] == L'>' || v[0] == L'<')) { op = v[0]; v.remove_prefix(1); }
    auto n = parseSize(v);
    if (!n) return false;
    if (op == L'<') q.maxSize = *n ? *n - 1 : 0;
    else if (op == L'>') q.minSize = *n + 1;
    else { q.minSize = *n - *n / 20; q.maxSize = *n + *n / 20; }   // "size:10mb" means about 10 MB
    q.filesOnly = true;
    return true;
}

Query parse(std::wstring_view t) { SYSTEMTIME n; GetLocalTime(&n); return parse(t, n); }
Query parse(std::wstring_view t, const SYSTEMTIME& now) {
    Query q;
    for (size_t i = 0; i < t.size();) {
        if (iswspace(t[i])) { ++i; continue; }
        bool negate = t[i] == L'-' && i + 1 < t.size() && !iswspace(t[i + 1]);
        if (negate) ++i;
        std::wstring word; bool quoted = false;
        for (bool in = false; i < t.size() && (in || !iswspace(t[i])); ++i) { if (t[i] == L'"') { in = !in; quoted = true; } else word += t[i]; }
        if (word.empty()) continue;
        std::wstring low = lower(word);
        auto colon = low.find(L':');
        if (!negate && colon != std::wstring::npos && colon > 1 && colon + 1 <= low.size()) {
            auto name = low.substr(0, colon), v = low.substr(colon + 1);
            bool known = true, ok = true;
            if (name == L"ext") { for (auto& e : split(v, L',')) q.extensions.push_back(utf8(e.starts_with(L".") ? e.substr(1) : e)); q.filesOnly = true; ok = !v.empty(); }
            else if (name == L"size") ok = parseSizeRange(v, q);
            else if (name == L"date") ok = parseDate(v, now, q.after, q.before);
            else if (name == L"in") { q.folder = word.substr(colon + 1); ok = !q.folder.empty(); }
            else if (name == L"type") {
                ok = false;
                if (v == L"folder") q.foldersOnly = ok = true;
                else if (v == L"file") q.filesOnly = ok = true;
                else for (auto& [n, list] : kTypes) if (v == n) { for (auto& e : split(wide(list), L' ')) q.extensions.push_back(utf8(e)); q.filesOnly = ok = true; }
            }
            else known = false;
            if (known) { if (!ok && q.problem.empty() && !v.empty()) q.problem = L"Not understood: " + word; continue; }
        }
        Term term; term.negate = negate; term.path = low.find(L'\\') != std::wstring::npos;
        term.wildcard = !quoted && low.find_first_of(L"*?") != std::wstring::npos;
        term.text = utf8(low);
        if (term.wildcard && term.path && !term.text.starts_with("*")) term.text = "*" + term.text;
        q.terms.push_back(std::move(term));
    }
    return q;
}
bool wildcard(std::string_view p, std::string_view s) {
    size_t i = 0, j = 0, star = std::string_view::npos, mark = 0;
    while (j < s.size()) {
        if (i < p.size() && p[i] == '*') { star = i++; mark = j; }
        else if (i < p.size() && p[i] == '?') { ++i; ++j; while (j < s.size() && ((unsigned char)s[j] & 0xC0) == 0x80) ++j; }   // one character, not one byte
        else if (i < p.size() && p[i] == s[j]) { ++i; ++j; }
        else if (star != std::string_view::npos) { i = star + 1; j = ++mark; }
        else return false;
    }
    while (i < p.size() && p[i] == '*') ++i;
    return i == p.size();
}
}
