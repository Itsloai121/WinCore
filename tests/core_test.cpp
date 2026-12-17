#include "test.h"
#include "core/config.h"
#include "core/journal.h"
#include "core/json.h"
#include "core/system.h"
#include <shellapi.h>
#include <shlobj.h>
#include <atomic>
#include <thread>
using namespace wc;

TEST(text_converts_and_compares) {
    CHECK_EQ(wide(utf8(L"Grüße مرحبا 🎉")), std::wstring(L"Grüße مرحبا 🎉"));
    CHECK(iequals(L"ÀÉ.TXT", L"àé.txt"));
    CHECK(!iequals(L"a", L"ab"));
    CHECK_EQ(formatBytes(0), std::wstring(L"0 B"));
    CHECK_EQ(formatBytes(1536), std::wstring(L"1.50 KB"));
    CHECK_EQ(formatBytes(1023), std::wstring(L"1.00 KB"));
    CHECK_EQ(formatCount(1234567), std::wstring(L"1,234,567"));
    CHECK_EQ(parseSize(L"1.5 MB").value_or(0), 1572864ull);
    CHECK(!parseSize(L"10 apples"));
    CHECK(!parseSize(L"mb"));
}
TEST(paths) {
    CHECK_EQ(parentOf(L"C:\\a\\b"), std::wstring(L"C:\\a"));
    CHECK_EQ(parentOf(L"C:\\a"), std::wstring(L"C:\\"));
    CHECK_EQ(parentOf(L"C:\\"), std::wstring());
    CHECK_EQ(parentOf(L"\\\\server\\share"), std::wstring());
    CHECK_EQ(parentOf(L"\\\\server\\share\\x"), std::wstring(L"\\\\server\\share"));
    CHECK_EQ(extOf(L"C:\\a.b\\Photo.JPG"), std::wstring(L"jpg"));
    CHECK_EQ(extOf(L"C:\\a.b\\none"), std::wstring());
    CHECK(isInside(L"c:\\Users\\Me", L"C:\\users"));
    CHECK(!isInside(L"C:\\usersX", L"C:\\users"));
    CHECK_EQ(longPath(L"\\\\srv\\s\\f"), std::wstring(L"\\\\?\\UNC\\srv\\s\\f"));
}
TEST(json_round_trip_and_errors) {
    auto j = Json::parse(R"({"a":[1,2.5,-3e2,true,null],"b":{"c":"x\n\u00e9\ud83c\udf89"}})");
    REQUIRE(j);
    CHECK_EQ(j->path(L"b.c").str(), std::wstring(L"x\né🎉"));
    CHECK_EQ((*j)[L"a"].items()[2].number(), -300.0);
    auto again = Json::parse(j->dump());
    CHECK(again && *again == *j);
    for (auto* bad : {"", "{", "[1,]", "{\"a\":1,\"a\":2}", "nul", "\"abc", "1 2", "{\"a\" 1}", "\"\\x\"", "\xff\xfe"}) CHECK(!Json::parse(bad));
    CHECK(!Json::parse(std::string(5000, '[')));   // must not overflow the stack
}
TEST(atomic_write_replaces_whole_file) {
    auto f = join(test::folder(), L"sub\\file.txt");
    CHECK_OK(writeFileAtomic(f, "one"));
    CHECK_OK(writeFileAtomic(f, "second"));
    CHECK_EQ(readFile(f).value_or(""), std::string("second"));
    int left = 0; listFolder(parentOf(f), [&](auto&) { ++left; return true; });
    CHECK_EQ(left, 1);   // no temporary files left behind
}
TEST(atomic_write_keeps_old_file_when_it_cannot_replace) {
    auto f = join(test::folder(), L"locked.txt");
    CHECK_OK(writeFileAtomic(f, "old"));
    Handle hold(CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    CHECK(!writeFileAtomic(f, "new"));
    hold.reset();
    CHECK_EQ(readFile(f).value_or(""), std::string("old"));
}
TEST(list_folder_handles_strange_names) {
    auto d = test::folder();
    std::wstring deep = d;
    while (deep.size() < 400) { deep = join(deep, std::wstring(50, L'x')); REQUIRE(makeFolders(deep)); }
    CHECK_OK(writeFileAtomic(join(deep, L"مرحبا 🎉.txt"), "hi"));
    HANDLE dot = CreateFileW((longPath(deep) + L"\\trailing.").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    CHECK(dot != INVALID_HANDLE_VALUE); CloseHandle(dot);
    std::vector<std::wstring> names;
    CHECK_EQ(listFolder(deep, [&](const DirEntry& e) { names.emplace_back(e.name); return true; }), 0ul);
    CHECK_EQ(names.size(), size_t(2));
    CHECK_EQ(listFolder(join(d, L"missing"), [](auto&) { return true; }), (DWORD)ERROR_FILE_NOT_FOUND);
}
TEST(config_defaults_and_save) {
    CHECK_OK(Config::reset());
    CHECK_EQ(Config::load().num(L"bar.size"), 44);
    CHECK_OK(Config::set(L"bar.size", 60));
    CHECK_OK(Config::set(L"bar.edge", L"left"));
    auto c = Config::load();
    CHECK_EQ(c.num(L"bar.size"), 60);
    CHECK_EQ(c.str(L"bar.edge"), std::wstring(L"left"));
    CHECK(c.note().empty());
}
TEST(config_rejects_bad_values_and_keeps_unknown_ones) {
    CHECK_OK(writeFileAtomic(Config::file(), R"({"bar":{"size":9999,"edge":"middle","labels":"yes","future":5},"search":{"folders":[1]}})"));
    auto c = Config::load();
    CHECK_EQ(c.num(L"bar.size"), 44);
    CHECK_EQ(c.str(L"bar.edge"), std::wstring(L"top"));
    CHECK_EQ(c.num(L"bar.future"), 5);
    CHECK(!c.note().empty());
    CHECK_OK(Config::reset());
}
TEST(config_recovers_from_a_damaged_file) {
    CHECK_OK(Config::reset());
    CHECK_OK(Config::set(L"bar.size", 50));
    CHECK_OK(Config::set(L"bar.size", 51));   // the backup now holds 50
    CHECK_OK(writeFileAtomic(Config::file(), "{\"bar\": {\"si"));
    auto c = Config::load();
    CHECK_EQ(c.num(L"bar.size"), 50);
    CHECK(!c.note().empty());
    for (int i = 0; i < 14; ++i) { CHECK_OK(Config::set(L"bar.size", 30 + i)); Sleep(2); }
    CHECK_EQ(Config::backups().size(), size_t(10));
    CHECK_OK(Config::reset());
}
TEST(config_saves_from_many_threads_lose_nothing) {
    CHECK_OK(Config::reset());
    std::atomic<int> errors = 0;
    {
        std::vector<std::jthread> t;
        for (int i = 0; i < 6; ++i) t.emplace_back([&, i] { for (int k = 0; k < 4; ++k) if (!Config::set(std::format(L"test.t{}k{}", i, k), k)) ++errors; });
    }
    CHECK_EQ(errors.load(), 0);
    CHECK_EQ(Config::load().root()[L"test"].members().size(), size_t(24));
    CHECK_OK(Config::update([](Json& j) { j.erase(L"test"); }));
}

static const std::wstring kKey = L"Software\\WinCoreTest";
static std::wstring regText(const wchar_t* n) { auto v = journal::readRegistry(HKEY_CURRENT_USER, kKey, n); return v ? v->asText() : L"<none>"; }
TEST(journal_restores_registry_values) {
    RegDeleteTreeW(HKEY_CURRENT_USER, kKey.c_str());
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey.c_str(), L"had", REG_SZ, L"old", 8);
    using journal::RegValue;
    CHECK_OK(journal::setRegistry(L"t", kKey, L"had", RegValue::text(L"new")));
    CHECK_OK(journal::setRegistry(L"t", kKey, L"had", RegValue::text(L"newer")));   // the first old value must survive
    CHECK_OK(journal::setRegistry(L"t", kKey, L"fresh", RegValue::number(7)));
    CHECK_OK(journal::setRegistry(L"other", kKey, L"stays", RegValue::text(L"x")));
    CHECK_EQ(regText(L"had"), std::wstring(L"newer"));
    CHECK_EQ(journal::pending(L"t").size(), size_t(2));
    auto u = journal::undo(L"t");
    CHECK_EQ(u.restored, 2); CHECK_EQ(u.failed, 0);
    CHECK_EQ(regText(L"had"), std::wstring(L"old"));
    CHECK_EQ(regText(L"fresh"), std::wstring(L"<none>"));
    CHECK_EQ(regText(L"stays"), std::wstring(L"x"));
    CHECK_EQ(journal::undo().restored, 1);
    CHECK(journal::pending().empty());
    RegDeleteTreeW(HKEY_CURRENT_USER, kKey.c_str());
}
TEST(journal_leaves_values_changed_by_others) {
    RegDeleteTreeW(HKEY_CURRENT_USER, kKey.c_str());
    CHECK_OK(journal::setRegistry(L"t", kKey, L"v", journal::RegValue::text(L"ours")));
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey.c_str(), L"v", REG_SZ, L"theirs", 14);
    auto u = journal::undo(L"t");
    CHECK_EQ(u.leftAlone, 1); CHECK_EQ(u.notes.size(), size_t(1));
    CHECK_EQ(regText(L"v"), std::wstring(L"theirs"));
    CHECK(journal::pending().empty());
    RegDeleteTreeW(HKEY_CURRENT_USER, kKey.c_str());
}
TEST(journal_moves_files_back) {
    auto a = join(test::folder(), L"a.lnk"), b = join(test::folder(), L"off\\a.lnk");
    CHECK_OK(writeFileAtomic(a, "x"));
    CHECK_OK(journal::moveFile(L"t", a, b));
    CHECK(!exists(a) && exists(b));
    CHECK_EQ(journal::undo(L"t").restored, 1);
    CHECK(exists(a) && !exists(b));
    CHECK(!journal::moveFile(L"t", join(test::folder(), L"none"), b));
    CHECK(journal::pending().empty());   // a change that failed leaves nothing to undo
}
TEST(journal_refuses_changes_when_it_cannot_record_them) {
    CHECK_OK(writeFileAtomic(journal::file(), "not json"));
    CHECK(!journal::setRegistry(L"t", kKey, L"v", journal::RegValue::text(L"x")));
    CHECK_EQ(regText(L"v"), std::wstring(L"<none>"));
    DeleteFileW(journal::file().c_str());
}
TEST(journal_restores_priority_and_ignores_ended_programs) {
    auto p = runProgram(join(knownFolder(FOLDERID_System), L"cmd.exe"), {L"/c", L"ping -n 30 127.0.0.1 >nul"}, CREATE_NO_WINDOW);
    REQUIRE(p);
    DWORD id = GetProcessId(p->get());
    CHECK_OK(journal::setPriority(L"t", id, BELOW_NORMAL_PRIORITY_CLASS));
    CHECK_EQ(GetPriorityClass(p->get()), (DWORD)BELOW_NORMAL_PRIORITY_CLASS);
    CHECK_EQ(journal::undo(L"t").restored, 1);
    CHECK_EQ(GetPriorityClass(p->get()), (DWORD)NORMAL_PRIORITY_CLASS);
    CHECK_OK(journal::setPriority(L"t", id, BELOW_NORMAL_PRIORITY_CLASS));
    TerminateProcess(p->get(), 0); WaitForSingleObject(p->get(), 5000); p->reset();
    auto u = journal::undo(L"t");
    CHECK_EQ(u.failed, 0);
    CHECK(journal::pending().empty());
}
TEST(signatures) {
    CHECK_EQ(sha256("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    auto k = makeKeyPair(), other = makeKeyPair();
    REQUIRE(k && other);
    auto s = sign("data", k->privateKey);
    REQUIRE(s);
    CHECK(verifySignature("data", *s, k->publicKey));
    CHECK(!verifySignature("Data", *s, k->publicKey));
    CHECK(!verifySignature("data", *s, other->publicKey));
    CHECK(!verifySignature("data", "", k->publicKey));
    CHECK(!verifySignature("data", *s, ""));
}
TEST(arguments_survive_quoting) {
    for (std::wstring a : {L"plain", L"", L"two words", L"C:\\path\\", L"C:\\a b\\", L"say \"hi\"", L"a\\\"b", L"\\\\srv\\x y\\\\"}) {
        int n = 0; LocalMem m(CommandLineToArgvW((L"x.exe " + quoteArg(a)).c_str(), &n));
        CHECK_EQ(n, 2);
        if (n == 2) CHECK_EQ(std::wstring(static_cast<PWSTR*>(m.get())[1]), a);
    }
}
TEST(windows_version_check) {
    CHECK(!unsupportedReason(windowsInfo()));
    CHECK(unsupportedReason({10, 0, 14393, 0, false}).has_value());
    CHECK(unsupportedReason({6, 1, 7601, 0, false}).has_value());
    CHECK(!unsupportedReason({10, 0, 30000, 0, false}));   // newer Windows versions must keep working
}
