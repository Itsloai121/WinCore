// Turns what the user types into a filter.
//   report 2026          names containing both words          "year end"        exact phrase
//   -draft               names without the word               *.pdf  IMG_??.*   wildcards
//   ext:pdf,docx         file types by ending                 type:image        folder, file, image, video, audio, document, archive, program
//   size:>10mb size:<1gb                                      date:today, yesterday, week, month, year, 2026-01-31, >2026-01-31
//   in:C:\Work           only below a folder                  work\report       a backslash searches the whole path
#pragma once
#include "core/win.h"
#include <optional>
namespace wc::search {
struct Term { std::string text; bool negate = false, wildcard = false, path = false; };   // text: UTF-8, lower case
struct Query {
    std::vector<Term> terms;
    std::vector<std::string> extensions;        // lower case, without the dot
    bool foldersOnly = false, filesOnly = false;
    uint64_t minSize = 0, maxSize = UINT64_MAX;
    uint64_t after = 0, before = UINT64_MAX;    // modified time as FILETIME ticks
    std::wstring folder;
    std::wstring problem;                       // set when a filter could not be understood
    bool empty() const { return terms.empty() && extensions.empty() && !foldersOnly && !filesOnly && !minSize && maxSize == UINT64_MAX && !after && before == UINT64_MAX; }
};
Query parse(std::wstring_view text);
Query parse(std::wstring_view text, const SYSTEMTIME& localNow);
bool wildcard(std::string_view pattern, std::string_view text);   // * and ?, both sides already lower case
}
