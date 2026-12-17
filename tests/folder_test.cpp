#include "test.h"
#include "engine/files/folder.h"
#include "engine/files/shell.h"
#include "engine/search/service.h"
#include <wincodec.h>
#include <atomic>
using namespace wc; using namespace wc::files;
static std::wstring order(std::vector<Item> v, Sort by, bool desc = false) { sortItems(v, by, desc); std::wstring s; for (auto& i : v) s += i.name + L"|"; return s; }
TEST(folder_order) {
    std::vector<Item> v{{L"file 10.txt", 5, 3, 0, {}}, {L"File 9.txt", 7, 1, 0, {}}, {L"b.pdf", 1, 2, 0, {}}, {L"zoo", 0, 9, FILE_ATTRIBUTE_DIRECTORY, {}}, {L"App", 0, 1, FILE_ATTRIBUTE_DIRECTORY, {}}};
    CHECK_EQ(order(v, Sort::Name), L"App|zoo|b.pdf|File 9.txt|file 10.txt|"); CHECK_EQ(order(v, Sort::Name, true), L"zoo|App|file 10.txt|File 9.txt|b.pdf|"); CHECK_EQ(order(v, Sort::Size, true), L"App|zoo|File 9.txt|file 10.txt|b.pdf|");
    CHECK_EQ(order(v, Sort::Modified), L"App|zoo|File 9.txt|b.pdf|file 10.txt|"); CHECK_EQ(order(v, Sort::Type), L"App|zoo|b.pdf|File 9.txt|file 10.txt|");
    CHECK_EQ(typeText(v[2]), L"PDF file"); CHECK_EQ(typeText(v[3]), L"Folder"); CHECK_EQ(typeText({L"README"}), L"File");
    std::vector<Item> big; for (int i = 20000; i-- > 0;) big.push_back({L"n" + std::to_wstring(i)}); sortItems(big, Sort::Name, false); CHECK_EQ(big[0].name, L"n0"); CHECK_EQ(big[10].name, L"n10"); CHECK_EQ(big.back().name, L"n19999");
}
TEST(folder_reading) {
    auto f = test::folder(); std::atomic<bool> stop{false}; CHECK_OK(writeFileAtomic(join(f, L"a.txt"), "12345")); CHECK_OK(writeFileAtomic(join(f, L"h.txt"), "1")); SetFileAttributesW(join(f, L"h.txt").c_str(), FILE_ATTRIBUTE_HIDDEN);
    auto r = readFolder(f, false, stop); REQUIRE(r); CHECK_EQ(r->size(), 1u); CHECK_EQ((*r)[0].size, 5ull); CHECK_EQ(readFolder(f, true, stop)->size(), 2u); CHECK(!readFolder(join(f, L"no"), true, stop)); CHECK(!drives().empty());
    auto n = newFolder(nullptr, f); CHECK_OK(n); CHECK_EQ(nameOf(*n), L"New folder"); CHECK_EQ(nameOf(*newFolder(nullptr, f)), L"New folder (2)");
    auto s = findItems(f, L"a.txt", 10, false, stop); CHECK_EQ(s.items.size(), 1u); CHECK_EQ(s.indexed, false); if (!s.items.empty()) CHECK(iequals(s.items[0].where, join(f, L"a.txt")));   // no search program running here: reads the folder itself
    CHECK_EQ(findItems(f, L"h.txt", 10, false, stop).items.size(), 0u); CHECK_EQ(findItems(f, L"h.txt", 10, true, stop).items.size(), 1u);
}
TEST(folder_watch) {
    auto f = test::folder(); std::atomic<int> n{0}; FolderWatch w; w.start(f, [&] { ++n; }); Sleep(100); CHECK_EQ(n.load(), 0);
    CHECK_OK(writeFileAtomic(join(f, L"x"), "1")); for (int i = 0; i < 40 && !n; ++i) Sleep(50); CHECK(n >= 1); w.stop(); int seen = n; CHECK_OK(writeFileAtomic(join(f, L"y"), "1")); Sleep(400); CHECK_EQ(n.load(), seen);
}
TEST(file_details_and_text) {
    bool t; CHECK_EQ(textPreview("a\nb\r\nc", t), L"a\r\nb\r\nc"); CHECK(t); textPreview(std::string_view("MZ\0\1", 4), t); CHECK(!t); CHECK_EQ(textPreview("\xEF\xBB\xBF\xD9\x85\xD9", t), L"\x0645"); CHECK(t); CHECK_EQ(textPreview(std::string_view("\xFF\xFEh\0i\0", 6), t), L"hi"); textPreview("\1\2\3\4", t); CHECK(!t);
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); auto f = join(test::folder(), L"n.txt"); CHECK_OK(writeFileAtomic(f, "hello")); auto d = details(f); CHECK_EQ(d.text, L"hello"); REQUIRE(d.facts.size() >= 3); CHECK_EQ(d.facts[0].second, L"5 B"); CHECK(details(f + L"x").facts.empty()); CoUninitialize();
}
TEST(folder_search_through_the_index) {
    auto f = join(test::folder(), L"data"); CHECK_OK(writeFileAtomic(join(f, L"sub\\\x0645\x0644\x0641 one.txt"), "12345")); CHECK_OK(writeFileAtomic(join(f, L"other.txt"), "1"));
    search::Service s; s.start(search::Rules::make({f}, {}, false), join(test::folder(), L"i.idx")); for (int i = 0; i < 100 && !s.ready(); ++i) Sleep(50); REQUIRE(s.ready());
    search::PipeServer p; CHECK_OK(p.start([&](const Json& q) { return search::answerQuery(s, q); })); std::atomic<bool> stop{false};
    auto r = files::findItems(join(f, L"sub"), L"txt", 10, false, stop); CHECK(r.indexed); CHECK_EQ(r.total, 1ull); REQUIRE(r.items.size() == 1);
    CHECK_EQ(r.items[0].name, L"\x0645\x0644\x0641 one.txt"); CHECK_EQ(r.items[0].size, 5ull); CHECK(r.items[0].modified > 0); CHECK(iequals(r.items[0].where, join(f, L"sub\\\x0645\x0644\x0641 one.txt"))); CHECK_EQ(files::findItems(f, L"type:folder", 10, false, stop).items.size(), 1u);
}
