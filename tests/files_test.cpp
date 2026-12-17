// Every path these tests copy, move or extract to lies in the test's own folder. Rules about real places (drives, Windows,
// user folders) are only checked with functions that look at a path and answer.
#include "test.h"
#include "engine/files/archive.h"
#include "engine/files/copy.h"
#include <winioctl.h>
using namespace wc; using namespace wc::files;
static void put(const std::wstring& p, std::string_view s) { CHECK_OK(writeFileAtomic(p, s)); }
static std::string get(const std::wstring& p) { auto r = readFile(p); return r ? *r : "<missing>"; }
static int count(const std::wstring& f, std::wstring_view part = {}) { int n = 0; listFolder(f, [&](const DirEntry& d) { if (part.empty() || d.name.find(part) != d.name.npos) ++n; if (d.folder() && !d.link()) n += count(join(f, d.name), part); return true; }); return n; }
static CopyResult go(const std::vector<std::wstring>& from, const std::wstring& to, CopyOptions o = {}) { CopyProgress p; std::atomic<bool> stop{false}; auto r = copyItems(from, to, o, p, stop); if (r.ok()) { CHECK_EQ(p.files.load(), p.totalFiles.load() ? p.totalFiles.load() : p.files.load()); } return r; }

TEST(copy_tree_with_difficult_names) {
    auto f = test::folder(), a = join(f, L"from"), to = join(f, L"to"); std::wstring deep = a; for (int i = 0; i < 8; ++i) deep = join(deep, std::wstring(45, L'd'));
    put(join(deep, L"deep.txt"), "deep"); put(join(a, L"\x0645\x0644\x0641 \U0001F600.txt"), "emoji"); put(join(a, L"dot."), "dot"); put(join(a, L"empty"), ""); CHECK_OK(makeFolders(join(a, L"empty folder"))); CHECK_OK(makeFolders(to));
    put(join(a, L"old.txt"), "old"); { Handle h(CreateFileW(join(a, L"old.txt").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr)); FILETIME t{0, 0x01C00000}; SetFileTime(h.get(), nullptr, nullptr, &t); } SetFileAttributesW(join(a, L"old.txt").c_str(), FILE_ATTRIBUTE_READONLY);
    auto r = go({a}, to); CHECK(r.ok()); CHECK_EQ(r.files, 5ull); CHECK_EQ(count(join(to, L"from")), count(a)); CHECK_EQ(count(to, L".part"), 0);
    auto b = join(to, L"from"); CHECK_EQ(get(join(b, deep.substr(a.size() + 1) + L"\\deep.txt")), "deep"); CHECK_EQ(get(join(b, L"\x0645\x0644\x0641 \U0001F600.txt")), "emoji"); CHECK_EQ(get(join(b, L"dot.")), "dot"); CHECK(isFolder(join(b, L"empty folder")));
    WIN32_FILE_ATTRIBUTE_DATA x{}; GetFileAttributesExW(join(b, L"old.txt").c_str(), GetFileExInfoStandard, &x); CHECK_EQ(x.ftLastWriteTime.dwHighDateTime, 0x01C00000ul); CHECK(x.dwFileAttributes & FILE_ATTRIBUTE_READONLY);
    auto again = go({join(a, L"empty")}, a); CHECK(again.ok()); CHECK(exists(join(a, L"empty (2)")));   // copy into the same folder
    for (auto& p : {join(a, L"old.txt"), join(b, L"old.txt")}) SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
}
TEST(copy_conflicts) {
    auto f = test::folder(), a = join(f, L"a"), b = join(f, L"b"); for (auto n : {L"1", L"2", L"3"}) { put(join(a, n), "new"); put(join(b, n), "old"); }
    std::vector<std::wstring> all{join(a, L"1"), join(a, L"2"), join(a, L"3")}; int asked = 0; CopyOptions o; o.threads = 1;
    auto r = go(all, b, o); CHECK_EQ(r.skipped, 3ull); CHECK_EQ(get(join(b, L"1")), "old");   // nobody to ask: never overwrite
    o.ask = [&](auto&, auto&, bool& every) { ++asked; every = asked == 2; return asked == 1 ? Conflict::Replace : Conflict::KeepBoth; };
    r = go(all, b, o); CHECK_EQ(asked, 2); CHECK_EQ(r.files, 3ull); CHECK_EQ(get(join(b, L"1")), "new"); CHECK_EQ(get(join(b, L"2")), "old"); CHECK_EQ(get(join(b, L"2 (2)")), "new"); CHECK_EQ(get(join(b, L"3 (2)")), "new");
    SetFileAttributesW(join(b, L"2").c_str(), FILE_ATTRIBUTE_READONLY); o.ask = [](auto&, auto&, bool&) { return Conflict::Replace; }; go({join(a, L"2")}, b, o); CHECK_EQ(get(join(b, L"2")), "new");
    o.ask = [](auto&, auto&, bool&) { return Conflict::Stop; }; r = go(all, b, o); CHECK(r.cancelled); CHECK_EQ(r.files, 0ull);
    CHECK_OK(makeFolders(join(b, L"x"))); put(join(a, L"x"), "file"); r = go({join(a, L"x")}, b, o); CHECK_EQ(r.failed.size(), 1u); CHECK(isFolder(join(b, L"x")));
}
TEST(copy_refuses_and_reports) {
    auto f = test::folder(); put(join(f, L"d\\in\\x"), "x"); auto r = go({join(f, L"d")}, join(f, L"d\\in")); CHECK_EQ(r.failed.size(), 1u); CHECK_EQ(count(join(f, L"d")), 2);
    r = go({join(f, L"gone"), join(f, L"d\\in\\x")}, f); CHECK_EQ(r.failed.size(), 1u); CHECK_EQ(r.files, 1ull);   // one problem does not stop the rest
    CHECK(!go({join(f, L"x")}, join(f, L"nowhere")).ok());
    put(join(f, L"locked"), "x"); CHECK_OK(makeFolders(join(f, L"t"))); Handle hold(CreateFileW(join(f, L"locked").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr));
    r = go({join(f, L"locked")}, join(f, L"t")); CHECK_EQ(r.failed.size(), 1u); CHECK_EQ(count(join(f, L"t")), 0);
}
TEST(copy_full_drive_starts_nothing) {
    auto f = test::folder(), big = join(f, L"huge"); CHECK_OK(makeFolders(join(f, L"t")));
    { Handle h(CreateFileW(big.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr)); DWORD n; CHECK(DeviceIoControl(h.get(), FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr)); LARGE_INTEGER s; s.QuadPart = 8ll << 40; CHECK(SetFilePointerEx(h.get(), s, nullptr, FILE_BEGIN) && SetEndOfFile(h.get())); }   // says 8 TB, takes no space
    put(join(f, L"small"), "s"); auto r = go({join(f, L"small"), big}, join(f, L"t")); REQUIRE(r.failed.size() == 1); CHECK_EQ(r.failed[0].error.code, (DWORD)ERROR_DISK_FULL); CHECK_EQ(count(join(f, L"t")), 0);
}
TEST(copy_cancel_leaves_no_half_file) {
    auto f = test::folder(); CHECK_OK(makeFolders(join(f, L"t"))); put(join(f, L"big"), std::string(60 << 20, 'b')); put(join(f, L"big2"), std::string(60 << 20, 'c'));
    for (bool move : {false, true}) {
        CopyProgress p; std::atomic<bool> stop{false}; std::jthread t([&] { while (p.bytes == 0 && !stop) Sleep(0); stop = true; }); CopyOptions o; o.move = move; o.neverRename = true;
        auto r = copyItems({join(f, L"big"), join(f, L"big2")}, join(f, L"t"), o, p, stop); stop = true; CHECK(r.cancelled); CHECK_EQ(count(join(f, L"t"), L".part"), 0); CHECK(count(join(f, L"t")) < 2);
        CHECK_EQ((int)exists(join(f, L"big")) + (int)exists(join(f, L"big2")) + (move ? count(join(f, L"t")) : 0) >= 2, true);   // nothing is lost
        for (auto n : {L"t\\big", L"t\\big2"}) DeleteFileW(join(f, n).c_str());
    }
}
TEST(move_inside_and_between_drives) {
    for (bool copyFirst : {false, true}) {
        auto f = join(test::folder(), copyFirst ? L"2" : L"1"), a = join(f, L"a"), t = join(f, L"t"); put(join(a, L"s\\1"), "1"); put(join(a, L"s\\2"), "2"); put(join(a, L"ro"), "r"); SetFileAttributesW(join(a, L"ro").c_str(), FILE_ATTRIBUTE_READONLY); put(join(t, L"a\\s\\1"), "old");
        CopyOptions o; o.move = true; o.neverRename = copyFirst;
        auto r = go({a}, t, o); CHECK_EQ(r.files, 2ull); CHECK_EQ(r.skipped, 1ull); CHECK_EQ(get(join(t, L"a\\s\\2")), "2"); CHECK_EQ(get(join(t, L"a\\s\\1")), "old"); CHECK_EQ(get(join(a, L"s\\1")), "1"); CHECK(!exists(join(a, L"s\\2")));   // the skipped one stays where it was
        o.ask = [](auto&, auto&, bool&) { return Conflict::Replace; }; r = go({a}, t, o); CHECK(!exists(a)); CHECK_EQ(get(join(t, L"a\\s\\1")), "1"); SetFileAttributesW(join(t, L"a\\ro").c_str(), FILE_ATTRIBUTE_NORMAL);
    }
}

// ---------------------------------------------------------------- archives
static uint32_t crc(std::string_view d) { uint32_t c = ~0u; for (unsigned char b : d) { c ^= b; for (int i = 0; i < 8; ++i) c = c >> 1 ^ (0xEDB88320 & (0 - (c & 1))); } return ~c; }
static std::string zipOf(const std::vector<std::pair<std::string, std::string>>& files, uint32_t lie = 0) {
    std::string out, dir; auto n = [](std::string& s, uint32_t v, int bytes) { while (bytes--) { s += (char)v; v >>= 8; } };
    for (auto& [name, data] : files) {
        uint32_t at = (uint32_t)out.size(); std::string h; n(h, 20, 2); n(h, 0x800, 2); n(h, 0, 2); n(h, 0x5A21, 4); n(h, crc(data) ^ lie, 4); n(h, (uint32_t)data.size(), 4); n(h, (uint32_t)data.size(), 4); n(h, (uint32_t)name.size(), 2); n(h, 0, 2);
        out += "PK\3\4"; out += h + name + data; dir += "PK\1\2"; n(dir, 20, 2); dir += h; n(dir, 0, 2); n(dir, 0, 2); n(dir, 0, 2); n(dir, 0, 4); n(dir, at, 4); dir += name;
    }
    uint32_t at = (uint32_t)out.size(); out += dir + "PK\5\6"; n(out, 0, 4); n(out, (uint32_t)files.size(), 2); n(out, (uint32_t)files.size(), 2); n(out, (uint32_t)dir.size(), 4); n(out, at, 4); n(out, 0, 2); return out;
}
static CopyResult extract(const std::wstring& z, const std::wstring& to, ExtractOptions o = {}) { CopyProgress p; std::atomic<bool> stop{false}; return extractArchive(z, to, o, p, stop); }
TEST(archive_round_trip) {
    auto f = test::folder(), a = join(f, L"data"); put(join(a, L"\x0645\x0644\x0641 \U0001F600.txt"), "unicode"); put(join(a, L"s\\big.bin"), std::string(3 << 20, 'z') + "end"); put(join(a, L"empty"), ""); CHECK_OK(makeFolders(join(a, L"nothing here")));
    for (auto ext : {L"zip", L"7z"}) {
        auto z = join(f, std::wstring(L"out.") + ext), to = join(f, std::wstring(L"to ") + ext); CopyProgress p; std::atomic<bool> stop{false};
        auto r = createArchive(z, {a}, p, stop); CHECK(r.ok()); for (auto& x : r.failed) CHECK_EQ(x.error.text(), L""); CHECK_EQ(r.files, 3ull); CHECK(readFile(z)->size() < 100000);
        auto l = listArchive(z, stop); CHECK_OK(l); if (l) CHECK_EQ(l->size() >= 5, true);
        r = extract(z, to); CHECK(r.ok()); CHECK_EQ(get(join(to, L"data\\\x0645\x0644\x0641 \U0001F600.txt")), "unicode"); CHECK_EQ(get(join(to, L"data\\s\\big.bin")).size(), (size_t)(3 << 20) + 3); CHECK(isFolder(join(to, L"data\\nothing here"))); CHECK_EQ(count(to, L".part"), 0);
        ExtractOptions one; one.only = {L"data\\s"}; r = extract(z, join(to, L"part"), one); CHECK_EQ(r.files, 1ull); CHECK(exists(join(to, L"part\\data\\s\\big.bin")));
        r = extract(z, to); CHECK_EQ(r.skipped, 3ull);   // never overwrites without asking
        CHECK(!createArchive(z, {a}, p, stop).ok()); CHECK_EQ(count(f, L".part"), 0);   // an archive with that name exists
    }
}
TEST(archive_hostile_names_stay_inside) {
    auto f = test::folder(), z = join(f, L"bad.zip"), to = join(f, L"in\\here");
    put(z, zipOf({{"ok.txt", "fine"}, {"../evil1.txt", "x"}, {"a/../../evil2.txt", "x"}, {"ok.txt:evil5", "x"}, {"con", "x"}, {"..\\evil6.txt", "x"}, {"good/sub.txt", "y"}}));
    auto r = extract(z, to); CHECK_EQ(r.files, 2ull); CHECK_EQ(r.failed.size(), 5u); CHECK_EQ(get(join(to, L"ok.txt")), "fine"); CHECK_EQ(get(join(to, L"good\\sub.txt")), "y"); CHECK_EQ(count(f, L"evil"), 0); CHECK(get(join(to, L"ok.txt:evil5")) == "<missing>");
    for (auto n : {L"..", L"a\\..\\b", L"C:x", L"C:/evil.txt", L"/evil.txt", L"\\\\server\\share\\evil", L"\\a", L"nul", L"x.", L""}) CHECK(!safeEntryPath(n)); CHECK_EQ(*safeEntryPath(L"./a//b.txt"), L"a\\b.txt");
}
TEST(archive_damage_and_mark) {
    auto f = test::folder(), z = join(f, L"d.zip"); put(z, zipOf({{"a.txt", "hello"}}, 1)); auto r = extract(z, join(f, L"t")); CHECK_EQ(r.files, 0ull); CHECK(!r.failed.empty()); CHECK_EQ(count(join(f, L"t")), 0);   // wrong checksum
    put(z, "this is not a zip file at all"); std::atomic<bool> stop{false}; CHECK(!listArchive(z, stop));
    put(z, zipOf({{"a.txt", "hello"}})); { Handle h(CreateFileW((z + L":Zone.Identifier").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr)); DWORD n; WriteFile(h.get(), "[ZoneTransfer]\r\nZoneId=3\r\n", 26, &n, nullptr); }
    r = extract(z, join(f, L"t")); CHECK(r.ok()); CHECK(get(join(f, L"t\\a.txt:Zone.Identifier")).find("ZoneId=3") != std::string::npos);
    ExtractOptions o; o.keepFree = UINT64_MAX; r = extract(z, join(f, L"t2"), o); CHECK_EQ(r.files, 0ull); CHECK_EQ(count(join(f, L"t2")), 0);   // stops before the drive is full
}
// Small files are written by several threads, so the order on the disk is not the order in the archive.
TEST(archive_many_small_files) {
    auto f = test::folder(), z = join(f, L"many.zip"), to = join(f, L"to"); std::vector<std::pair<std::string, std::string>> v; for (int i = 0; i < 700; ++i) v.push_back({std::format("d{}/f{}.txt", i % 7, i), std::format("content {}", i)});
    v.push_back({"same.txt", "first"}); v.push_back({"SAME.txt", "second"});         // one name for Windows
    v.push_back({"thing", "a file"}); v.push_back({"thing/below.txt", "needs a folder with that name"}); put(z, zipOf(v));
    auto r = extract(z, to); CHECK_EQ(r.files, 702ull); CHECK_EQ(r.skipped, 1ull); CHECK_EQ(r.failed.size(), 1u); CHECK_EQ(get(join(to, L"same.txt")), "first"); CHECK_EQ(get(join(to, L"thing")), "a file"); CHECK_EQ(count(to, L".part"), 0);
    int wrong = 0; for (int i = 0; i < 700; ++i) wrong += get(join(to, std::format(L"d{}\\f{}.txt", i % 7, i))) != std::format("content {}", i); CHECK_EQ(wrong, 0);
    int asked = 0; ExtractOptions o; o.ask = [&](const std::wstring&, const std::wstring&, bool& all) { ++asked; all = true; return Conflict::Replace; }; put(join(to, L"d0\\f0.txt"), "old"); r = extract(z, to, o); CHECK_EQ(asked, 1); CHECK_EQ(get(join(to, L"d0\\f0.txt")), "content 0"); CHECK_EQ(get(join(to, L"same.txt")), "second");
}
TEST(archive_stop_leaves_no_half_files) {
    auto f = test::folder(), z = join(f, L"many.zip"), to = join(f, L"to"); std::vector<std::pair<std::string, std::string>> v; for (int i = 0; i < 3000; ++i) v.push_back({std::format("f{}.txt", i), std::string(5000, 'x')}); put(z, zipOf(v));
    CopyProgress p; std::atomic<bool> stop{false}; std::jthread t([&](std::stop_token s) { while (!s.stop_requested() && p.files < 20) Sleep(1); stop = true; }); auto r = extractArchive(z, to, {}, p, stop); t.request_stop(); t.join();
    CHECK(r.cancelled); CHECK(r.files >= 20 && r.files < 3000); CHECK_EQ(count(to, L".part"), 0); CHECK_EQ((uint64_t)count(to), r.files); int wrong = 0; listFolder(to, [&](const DirEntry& d) { wrong += d.size != 5000; return true; }); CHECK_EQ(wrong, 0);
}
