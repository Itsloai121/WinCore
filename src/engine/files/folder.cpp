#include "folder.h"
#include "core/fs.h"
#include "core/text.h"
#include "engine/search/service.h"
#include <propkey.h>
#include <propsys.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <algorithm>
#include <execution>
#include <format>
namespace wc::files {
using Microsoft::WRL::ComPtr;
Result<std::vector<Item>> readFolder(const std::wstring& path, bool hidden, const std::atomic<bool>& stop) {
    std::vector<Item> v;
    DWORD e = listFolder(path, [&](const DirEntry& d) {
        if (hidden || !d.hidden()) v.push_back({std::wstring(d.name), d.size, (uint64_t)d.modified.dwHighDateTime << 32 | d.modified.dwLowDateTime, d.attributes, {}});
        return !stop.load(std::memory_order_relaxed);
    });
    if (e) return fail(e == ERROR_ACCESS_DENIED ? L"You do not have permission to look inside this folder" : L"This folder cannot be opened", e);
    return v;
}
int compareNames(std::wstring_view a, std::wstring_view b) {
    int r = CompareStringEx(LOCALE_NAME_USER_DEFAULT, SORT_DIGITSASNUMBERS | LINGUISTIC_IGNORECASE, a.data(), (int)a.size(), b.data(), (int)b.size(), nullptr, nullptr, 0);
    return r && r != CSTR_EQUAL ? r - CSTR_EQUAL : CompareStringOrdinal(a.data(), (int)a.size(), b.data(), (int)b.size(), FALSE) - CSTR_EQUAL;
}
void sortItems(std::vector<Item>& v, Sort by, bool desc) {
    auto less = [=](const Item& a, const Item& b) {
        if (a.folder() != b.folder()) return a.folder();
        int c = 0;
        if (by == Sort::Size) c = a.size < b.size ? -1 : a.size > b.size;
        else if (by == Sort::Modified) c = a.modified < b.modified ? -1 : a.modified > b.modified;
        else if (by == Sort::Type && !a.folder()) c = extOf(a.name).compare(extOf(b.name));
        if (!c) { c = compareNames(a.name, b.name); if (by != Sort::Name) return c < 0; }
        return desc ? c > 0 : c < 0;
    };
    if (v.size() > 5000) std::stable_sort(std::execution::par, v.begin(), v.end(), less); else std::stable_sort(v.begin(), v.end(), less);
}
std::wstring typeText(const Item& i) {
    if (i.folder()) return L"Folder";
    auto e = extOf(i.name); if (e.empty() || e.size() > 12) return L"File";
    for (auto& c : e) c = (wchar_t)towupper(c);
    return e + L" file";
}
std::vector<Item> drives() {
    std::vector<Item> v; wchar_t d[256]{}; GetLogicalDriveStringsW(255, d);
    for (const wchar_t* p = d; *p; p += wcslen(p) + 1) {
        UINT t = GetDriveTypeW(p); if (t == DRIVE_NO_ROOT_DIR || t == DRIVE_UNKNOWN) continue;
        wchar_t label[64]{}; ULARGE_INTEGER total{}, free{}; bool ready = GetVolumeInformationW(p, label, 64, nullptr, nullptr, nullptr, nullptr, 0) && GetDiskFreeSpaceExW(p, nullptr, &total, &free);
        const wchar_t* kind = t == DRIVE_REMOVABLE ? L"USB drive" : t == DRIVE_REMOTE ? L"Network drive" : t == DRIVE_CDROM ? L"Disc drive" : L"Local disk";
        v.push_back({std::format(L"{} ({})", *label ? label : kind, std::wstring_view(p, 2)), total.QuadPart, ready ? free.QuadPart : 0, FILE_ATTRIBUTE_DIRECTORY, p});
    }
    return v;
}
Found findItems(const std::wstring& where, const std::wstring& text, size_t max, bool hidden, const std::atomic<bool>& stop) {
    Found f; auto full = where.empty() || text.find(L"in:") != text.npos ? text : std::format(L"{} in:\"{}\"", text, where);
    auto q = search::parse(full); f.problem = q.problem;
    if (Json j = Json::object(); !hidden && !stop) {   // the index leaves out hidden files, so it cannot answer for them
        j.set(L"q", full); j.set(L"max", (uint64_t)max);
        if (auto a = search::ask(j, 2000); a && (*a)[L"ready"].boolean()) {
            f.indexed = true; f.total = (uint64_t)(*a)[L"total"].number();
            for (auto& h : (*a)[L"hits"].items()) { auto p = h[L"p"].str(); f.items.push_back({nameOf(p), (uint64_t)h[L"s"].number(), _wcstoui64(h[L"m"].str().c_str(), nullptr, 10), h[L"d"].boolean() ? (DWORD)FILE_ATTRIBUTE_DIRECTORY : 0, p}); }
            return f;
        }
    }
    search::Index x; x.scan(search::Rules::make(where.empty() ? std::vector<std::wstring>{} : std::vector{where}, {L"$Recycle.Bin", L"System Volume Information"}, hidden), stop, false);
    auto r = x.find(q, max, [&] { return stop.load(); }); f.total = r.total;
    for (auto& h : r.hits) f.items.push_back({nameOf(h.path), h.size, h.modified, h.folder ? (DWORD)FILE_ATTRIBUTE_DIRECTORY : 0, h.path});
    return f;
}
std::wstring textPreview(std::string_view s, bool& isText) {
    isText = false; std::wstring w;
    if (s.size() >= 2 && (uint8_t)s[0] == 0xFF && (uint8_t)s[1] == 0xFE) w.assign(reinterpret_cast<const wchar_t*>(s.data() + 2), (s.size() - 2) / 2);
    else {
        if (s.starts_with("\xEF\xBB\xBF")) s.remove_prefix(3);
        if (s.find('\0') != s.npos) return {};
        size_t n = s.size(); for (int i = 0; i < 3 && n && ((uint8_t)s[n - 1] & 0xC0) == 0x80; ++i) --n;   // the cut may have split the last character
        if (n && (uint8_t)s[n - 1] >= 0xC0) --n; else n = s.size();
        if (validUtf8(s.substr(0, n))) w = wide(s.substr(0, n));
        else { int k = MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), nullptr, 0); w.resize((size_t)k); MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), w.data(), k); }
    }
    size_t odd = 0; for (wchar_t c : w) if (c < 32 && c != L'\n' && c != L'\r' && c != L'\t' && c != L'\f' && c != 27) ++odd;
    if (odd * 100 > w.size()) return {};
    isText = true; std::wstring out; out.reserve(w.size() + w.size() / 20);
    for (size_t i = 0; i < w.size(); ++i) { if (w[i] == L'\n' && (i == 0 || w[i - 1] != L'\r')) out += L'\r'; if (w[i]) out += w[i]; }
    return out;
}
Details details(const std::wstring& path) {
    Details d; WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(longPath(path).c_str(), GetFileExInfoStandard, &a)) return d;
    bool folder = a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY, online = a.dwFileAttributes & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE); uint64_t size = (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow;
    if (!folder) d.facts.emplace_back(L"Size", formatBytes(size));
    d.facts.emplace_back(L"Changed", formatTime(a.ftLastWriteTime)); d.facts.emplace_back(L"Created", formatTime(a.ftCreationTime));
    if (online) { d.facts.emplace_back(L"Stored", L"Online only"); return d; }
    if (folder) return d;
    ComPtr<IShellItem2> i; ComPtr<IPropertyStore> s;
    if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&i))) && SUCCEEDED(i->GetPropertyStore(GPS_BESTEFFORT, IID_PPV_ARGS(&s)))) {
        static const std::pair<const wchar_t*, const PROPERTYKEY*> keys[] = {{L"Dimensions", &PKEY_Image_Dimensions}, {L"Taken", &PKEY_Photo_DateTaken}, {L"Camera", &PKEY_Photo_CameraModel}, {L"Length", &PKEY_Media_Duration}, {L"Width", &PKEY_Video_FrameWidth}, {L"Height", &PKEY_Video_FrameHeight},
            {L"Artist", &PKEY_Music_Artist}, {L"Album", &PKEY_Music_AlbumTitle}, {L"Title", &PKEY_Title}, {L"Author", &PKEY_Author}, {L"Pages", &PKEY_Document_PageCount}, {L"Version", &PKEY_FileVersion}, {L"Description", &PKEY_FileDescription}, {L"Publisher", &PKEY_Company}};
        for (auto& [label, key] : keys) {
            PROPVARIANT v; PropVariantInit(&v); ComMem t;
            if (SUCCEEDED(s->GetValue(*key, &v)) && v.vt != VT_EMPTY && SUCCEEDED(PSFormatForDisplayAlloc(*key, v, PDFF_DEFAULT, t.put())) && t.get() && *t.get()) d.facts.emplace_back(label, t.get());
            PropVariantClear(&v);
        }
    }
    static const wchar_t* never[] = {L"exe", L"dll", L"zip", L"7z", L"png", L"jpg", L"jpeg", L"gif", L"mp4", L"mp3", L"pdf", L"docx", L"xlsx", L"pptx"}; auto e = extOf(path);
    if (size && std::ranges::none_of(never, [&](auto* n) { return e == n; })) {
        Handle h(CreateFileW(longPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr)); std::string b(32 << 10, 0); DWORD n = 0; bool text;
        if (h && ReadFile(h.get(), b.data(), (DWORD)b.size(), &n, nullptr)) d.text = textPreview({b.data(), n}, text);
    }
    return d;
}
void FolderWatch::start(const std::wstring& path, std::function<void()> fn) {
    stop(); quit_ = Handle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    thread_ = std::jthread([path = longPath(path), fn = std::move(fn), quit = quit_.get()] {
        HANDLE c = FindFirstChangeNotificationW(path.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_ATTRIBUTES);
        if (c == INVALID_HANDLE_VALUE) return;
        HANDLE h[] = {quit, c};
        while (WaitForMultipleObjects(2, h, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            if (WaitForSingleObject(quit, 250) == WAIT_OBJECT_0) break;
            if (!FindNextChangeNotification(c)) { fn(); break; }   // before telling, so nothing after this moment is missed
            fn();
        }
        FindCloseChangeNotification(c);
    });
}
void FolderWatch::stop() { if (thread_.joinable()) { SetEvent(quit_.get()); thread_.join(); } }
}
