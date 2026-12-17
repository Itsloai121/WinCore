// Tests never ask WinCore to delete anything outside their own folder: the safety rules are checked through functions that
// only look at a path and answer yes or no.
#include "test.h"
#include "engine/disk/tree.h"
#include "engine/files/shell.h"
#include <cmath>
using namespace wc;
static void put(const std::wstring& p, std::string_view s) { CHECK_OK(writeFileAtomic(p, s)); }
TEST(disk_sizes) {
    auto f = test::folder(); put(join(f, L"a\\big.bin"), std::string(300000, 'x')); put(join(f, L"a\\b\\small.txt"), "hi"); put(join(f, L"c\\\x0645\x0644\x0641 \U0001F600.txt"), std::string(5000, 'y'));
    CHECK(CreateSymbolicLinkW(join(f, L"loop").c_str(), f.c_str(), SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) || GetLastError() == ERROR_PRIVILEGE_NOT_HELD);
    disk::Tree t; std::atomic<bool> stop{false}; disk::Tree::Progress p; CHECK_OK(t.scan(f, stop, p));
    CHECK_EQ(t.at(0).size, 305002ull); CHECK_EQ(t.at(0).files, 3u); CHECK(t.at(0).used >= 300000); CHECK_EQ(t.denied(), 0u);
    auto c = t.children(0); REQUIRE(c.size() >= 2); CHECK_EQ(t.name(c[0]), L"a"); CHECK_EQ(t.at(c[0]).size, 300002ull);
    auto l = t.largest(2); REQUIRE(l.size() == 2); CHECK_EQ(t.name(l[0]), L"big.bin"); CHECK_EQ(t.path(l[0]), join(f, L"a\\big.bin"));
    auto y = t.types(0, 10); CHECK_EQ(y[0].type, L".bin"); auto y2 = t.types(0, 1); REQUIRE(y2.size() == 1); CHECK_EQ(y2[0].type, L"(all other types)");
    uint32_t a = t.find(join(f, L"A")); REQUIRE(a != disk::kNone);
    t.remove(a); CHECK_EQ(t.at(0).size, 5000ull); CHECK_EQ(t.largest(9).size(), 1u); CHECK_EQ(t.find(join(f, L"a\\b")), disk::kNone);   // numbers only, the files stay
    CHECK(exists(join(f, L"a\\big.bin")));
    CHECK(!t.scan(join(f, L"nothing"), stop, p));
}
TEST(disk_duplicates) {
    auto f = test::folder(); std::string big(200000, 'q'), other = big; other[150000] = 'z';   // differs only after the first 64 KB
    put(join(f, L"1.bin"), big); put(join(f, L"sub\\2.bin"), big); put(join(f, L"3.bin"), other); put(join(f, L"tiny1"), "same"); put(join(f, L"tiny2"), "same");
    CHECK(CreateHardLinkW(join(f, L"hard.bin").c_str(), join(f, L"1.bin").c_str(), nullptr));
    disk::Tree t; std::atomic<bool> stop{false}; disk::Tree::Progress p; CHECK_OK(t.scan(f, stop, p)); disk::DuplicateProgress d;
    auto g = disk::findDuplicates(t, 1000, stop, d); REQUIRE(g.size() == 1); CHECK_EQ(g[0].files.size(), 2u); CHECK_EQ(g[0].wasted(), 200000ull);
    CHECK_EQ(disk::findDuplicates(t, 1, stop, d).size(), 2u);
    put(join(f, L"sub\\2.bin"), "changed since the scan"); CHECK_EQ(disk::findDuplicates(t, 1000, stop, d).size(), 0u);
    stop = true; CHECK(disk::findDuplicates(t, 1, stop, d).empty());
}
TEST(disk_treemap_fills_area) {
    std::vector<double> s{600, 300, 200, 50, 50, 7, 1, 0}; auto t = disk::treemap(s, {10, 20, 400, 250}); double area = 0;
    for (size_t i = 0; i < t.size(); ++i) {
        area += t[i].w * t[i].h;
        CHECK(t[i].x >= 9.9f && t[i].y >= 19.9f && t[i].x + t[i].w <= 410.1f && t[i].y + t[i].h <= 270.1f);
        CHECK(std::abs(t[i].w * t[i].h - s[i] * 100000 / 1208) < 1);
    }
    CHECK(std::abs(area - 100000) < 5);
    for (size_t i = 0; i < t.size(); ++i) for (size_t k = i + 1; k < t.size(); ++k) {
        double w = std::min(t[i].x + t[i].w, t[k].x + t[k].w) - std::max(t[i].x, t[k].x), h = std::min(t[i].y + t[i].h, t[k].y + t[k].h) - std::max(t[i].y, t[k].y);
        CHECK(w < .01 || h < .01);
    }
    CHECK(disk::treemap({}, {0, 0, 10, 10}).empty()); CHECK_EQ(disk::treemap({0, 0}, {0, 0, 10, 10})[0].w, 0.f);
}
TEST(files_protected_places) {
    wchar_t w[MAX_PATH]; GetWindowsDirectoryW(w, MAX_PATH); std::wstring drive(w, 3), ok = join(test::folder(), L"x.txt");
    for (auto p : {drive, std::wstring(w), join(w, L"System32\\notepad.exe"), drive + L"Users", drive + L"Program Files", drive + L"PAGEFILE.SYS", join(w, L"..\\Windows\\win.ini"), std::wstring()}) {
        CHECK(!files::protectedReason(p).empty()); CHECK(!files::mayRemove({ok, p}));
    }
    CHECK(files::protectedReason(ok).empty()); CHECK_OK(files::mayRemove({ok})); CHECK(!files::mayRemove({}));
}
TEST(files_names) {
    for (auto n : {L"", L"a?b", L"con", L"NUL.txt", L"com1", L"end.", L"a\\b"}) CHECK(!files::badName(n).empty());
    for (auto n : {L"a.txt", L".gitignore", L"\x0645\x0644\x0641", L"console"}) CHECK(files::badName(n).empty());
    auto f = test::folder(); put(join(f, L"r.tar.gz"), "1"); CHECK_EQ(nameOf(files::freeName(join(f, L"r.tar.gz"))), L"r.tar (2).gz");
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CHECK_OK(files::rename(nullptr, join(f, L"r.tar.gz"), L"new name.txt")); CHECK(exists(join(f, L"new name.txt"))); CHECK(!files::rename(nullptr, join(f, L"new name.txt"), L"a/b"));
    CoUninitialize();
}
