#include "test.h"
#include "core/system.h"
#include "engine/search/calc.h"
#include "engine/monitor/programs.h"
#include "engine/search/catalog.h"
#include "engine/search/index.h"
#include "engine/search/service.h"
#include <shlobj.h>
#include <algorithm>
using namespace wc;
using namespace wc::search;

static const SYSTEMTIME kNow = {2026, 12, 4, 17, 10, 30, 0, 0};
static std::wstring calc(const wchar_t* s) { auto r = calculate(s); return r ? formatNumber(*r) : L"error"; }
TEST(calculator) {
    CHECK_EQ(calc(L"2+2*2"), std::wstring(L"6"));
    CHECK_EQ(calc(L"(1+2)^3"), std::wstring(L"27"));
    CHECK_EQ(calc(L"2^3^2"), std::wstring(L"512"));
    CHECK_EQ(calc(L"-2^2"), std::wstring(L"-4"));
    CHECK_EQ(calc(L"0.1+0.2"), std::wstring(L"0.3"));
    CHECK_EQ(calc(L"200*15%"), std::wstring(L"30"));
    CHECK_EQ(calc(L"1,250.5 × 2"), std::wstring(L"2501"));
    CHECK_EQ(calc(L"0xff"), std::wstring(L"255"));
    CHECK_EQ(calc(L"5!"), std::wstring(L"120"));
    CHECK_EQ(calc(L"sqrt(16) + pi*0"), std::wstring(L"4"));
    CHECK_EQ(calc(L"10 mod 4"), std::wstring(L"2"));
    for (auto* bad : {L"1/0", L"2+", L"(2", L"2)", L"abc", L"", L"sqrt(-1)", L"1,5", L"1..2", L"10^999"}) CHECK_EQ(calc(bad), std::wstring(L"error"));
    CHECK(!calculate(std::wstring(400, L'(') + L"1"));
    CHECK(looksLikeMath(L"12*3")); CHECK(looksLikeMath(L"sqrt(9)"));
    CHECK(!looksLikeMath(L"2026")); CHECK(!looksLikeMath(L"my-file")); CHECK(!looksLikeMath(L"-draft")); CHECK(!looksLikeMath(L"report+2"));
}
TEST(query_filters) {
    auto q = parse(L"Report \"Year End\" -draft ext:pdf,.DOCX size:>10mb in:\"C:\\My Work\"", kNow);
    CHECK_EQ(q.terms.size(), size_t(3));
    CHECK_EQ(q.terms[1].text, std::string("year end"));
    CHECK(q.terms[2].negate);
    CHECK_EQ(q.extensions.size(), size_t(2)); CHECK_EQ(q.extensions[1], std::string("docx"));
    CHECK_EQ(q.minSize, (10ull << 20) + 1);
    CHECK_EQ(q.folder, std::wstring(L"C:\\My Work"));
    auto d = parse(L"date:today", kNow), y = parse(L"date:yesterday", kNow);
    CHECK(d.after && d.after == y.before);
    CHECK(parse(L"date:>2026-01-31", kNow).after > parse(L"date:2026-01-31", kNow).after);
    CHECK(!parse(L"size:banana", kNow).problem.empty());
    CHECK(!parse(L"date:2026-13-45", kNow).problem.empty());
    CHECK(parse(L"ratio:2", kNow).terms.size() == 1);   // unknown names are ordinary text
    CHECK(parse(L"   ", kNow).empty());
    CHECK(wildcard("*.pdf", "a.pdf")); CHECK(wildcard("img_??.*", "img_12.png")); CHECK(!wildcard("img_??.*", "img_1.png"));
    CHECK(wildcard("?.txt", utf8(L"é.txt"))); CHECK(wildcard("*a*b*c*", "xxaxxbxxc")); CHECK(!wildcard("a*b", "ac"));
}

static void put(const std::wstring& rel, size_t size = 1) { (void)writeFileAtomic(join(test::folder(), rel), std::string(size, 'x')); }
static std::vector<std::wstring> names(const Index& i, const wchar_t* q) { std::vector<std::wstring> v; for (auto& h : i.find(parse(q), 100).hits) v.push_back(nameOf(h.path)); std::ranges::sort(v); return v; }
static Rules rules(std::vector<std::wstring> exclude = {}) { return Rules::make({test::folder()}, exclude, true); }
static const std::atomic<bool> kGo{false};
TEST(index_finds_files) {
    put(L"Report 2026.pdf", 5000); put(L"report-draft.pdf"); put(L"Work\\Annual REPORT.docx"); put(L"Work\\résumé ÉTÉ.txt"); put(L"Work\\مرحبا 🎉.txt"); put(L"node_modules\\report.js");
    Index i; i.scan(rules({L"node_modules"}), kGo, false);
    CHECK_EQ(names(i, L"report").size(), size_t(3));
    CHECK_EQ(names(i, L"report -draft ext:pdf").size(), size_t(1));
    CHECK_EQ(names(i, L"été").size(), size_t(1));
    CHECK_EQ(names(i, L"مرحبا").size(), size_t(1));
    CHECK_EQ(names(i, L"size:>4kb").size(), size_t(1));
    CHECK_EQ(names(i, L"work\\annual").size(), size_t(1));
    CHECK_EQ(names(i, L"type:folder").size(), size_t(1));
    CHECK_EQ(names(i, L"*.docx").size(), size_t(1));
    CHECK_EQ(names(i, (L"report in:\"" + join(test::folder(), L"Work") + L"\"").c_str()).size(), size_t(1));
    CHECK(names(i, L"report in:C:\\nowhere").empty());
    auto f = i.find(parse(L"report 2026.pdf"), 1);
    CHECK_EQ(f.hits.size(), size_t(1)); CHECK_EQ(f.hits[0].path, join(test::folder(), L"Report 2026.pdf")); CHECK_EQ(f.hits[0].size, 5000ull);
}
TEST(index_follows_changes) {
    put(L"a\\one.txt"); put(L"a\\deep\\two.txt"); put(L"three.txt");
    Index i; i.scan(rules(), kGo, false);
    auto root = test::folder(), a = join(root, L"a");
    put(L"a\\new.txt"); DeleteFileW(join(a, L"one.txt").c_str());
    put(L"fresh\\inner\\four.txt");
    i.refresh({root, a}, rules(), kGo);
    CHECK_EQ(names(i, L"type:file").size(), size_t(4));
    MoveFileW(a.c_str(), join(root, L"renamed").c_str());
    i.refresh({root}, rules(), kGo);
    CHECK_EQ(names(i, L"renamed\\deep\\two").size(), size_t(1));
    CHECK(names(i, L"\\a\\").empty());
    put(L"renamed\\deep\\five.txt");   // folders found by a refresh must be known afterwards
    i.refresh({join(root, L"renamed\\deep")}, rules(), kGo);
    CHECK_EQ(names(i, L"five").size(), size_t(1));
    CHECK_OK(removeTree(join(root, L"renamed")));
    i.refresh({root}, rules(), kGo);
    CHECK_EQ(names(i, L"type:file").size(), size_t(2));
    i.refresh({join(root, L"gone\\for\\good")}, rules(), kGo);
}
TEST(index_does_not_follow_links) {
    put(L"real\\x.txt");
    auto cmd = runProgram(join(knownFolder(FOLDERID_System), L"cmd.exe"), {L"/c", L"mklink", L"/J", join(test::folder(), L"real\\loop"), test::folder()}, CREATE_NO_WINDOW);
    REQUIRE(cmd); WaitForSingleObject(cmd->get(), 5000);
    REQUIRE(exists(join(test::folder(), L"real\\loop")));
    Index i; i.scan(rules(), kGo, false);
    CHECK_EQ(names(i, L"x.txt").size(), size_t(1));
}
TEST(index_save_load_and_damage) {
    put(L"a\\b\\file.txt"); put(L"é.txt");
    auto file = join(test::folder(), L"..\\saved.idx"); auto r = rules();
    Index i; i.scan(r, kGo, false);
    CHECK_OK(i.save(file, r.fingerprint()));
    Index j; CHECK_OK(j.load(file, r.fingerprint()));
    CHECK_EQ(j.count(), i.count()); CHECK_EQ(names(j, L"b\\file").size(), size_t(1));
    put(L"a\\b\\later.txt"); j.refresh({join(test::folder(), L"a\\b")}, r, kGo);
    CHECK_EQ(names(j, L"later").size(), size_t(1));
    CHECK(!j.load(file, r.fingerprint() + 1));
    auto bytes = *readFile(file);
    for (size_t at : {size_t(0), size_t(20), size_t(60), bytes.size() / 2, bytes.size() - 1}) { auto b = bytes; b[at] ^= 0x5A; CHECK_OK(writeFileAtomic(file, b)); Index k; CHECK(!k.load(file, r.fingerprint())); }
    CHECK_OK(writeFileAtomic(file, bytes.substr(0, bytes.size() - 9))); Index k; CHECK(!k.load(file, r.fingerprint()));
    CHECK_OK(writeFileAtomic(file, "")); CHECK(!k.load(file, r.fingerprint()));
    DeleteFileW(file.c_str());
}
TEST(index_removes_many_files_and_stays_correct) {
    for (int k = 0; k < 300; ++k) put(std::format(L"d{}\\f{}.txt", k % 10, k));
    Index i; i.scan(rules(), kGo, false);
    CHECK_EQ(i.find(parse(L"type:file"), 10).total, 300ull);
    for (int d = 0; d < 9; ++d) CHECK_OK(removeTree(join(test::folder(), std::format(L"d{}", d))));
    i.refresh({test::folder()}, rules(), kGo);
    CHECK_EQ(i.find(parse(L"type:file"), 10).total, 30ull);
    CHECK_EQ(i.find(parse(L"type:file"), 10).hits.size(), size_t(10));
}
TEST(service_notices_new_files_and_answers_over_the_pipe) {
    put(L"first.txt");
    Service s; s.start(rules(), join(test::folder(), L"..\\service.idx"));
    for (int k = 0; k < 100 && !s.ready(); ++k) Sleep(20);
    CHECK(s.ready()); CHECK_EQ(names(s.index(), L"first").size(), size_t(1));
    PipeServer p; CHECK_OK(p.start([&](const Json& q) { return answerQuery(s, q); }));
    PipeServer second; CHECK(!second.start([](const Json&) { return Json(); }));   // the name cannot be taken twice
    put(L"sub\\second.txt");
    bool seen = false;
    for (int k = 0; k < 60 && !seen; ++k) {
        Sleep(100);
        Json q = Json::object(); q.set(L"q", L"second.txt"); auto a = ask(q);
        REQUIRE(a); seen = (*a)[L"total"].integer() == 1;
    }
    CHECK(seen);
    {   // a client that connects and says nothing must not block the others
      Handle silent;
      for (int k = 0; k < 50 && !silent; ++k) { silent = Handle(CreateFileW(pipeName().c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr)); if (!silent) Sleep(20); }
      CHECK(silent);
      Json q = Json::object(); q.set(L"q", L"first"); CHECK(ask(q, 5000).has_value()); }
    p.stop(); s.stop();
    CHECK(!ask(Json::object(), 100));
    CHECK(exists(join(test::folder(), L"..\\service.idx")));
}
TEST(catalog_matches) {
    CHECK(matchScore(L"Visual Studio Code", L"vsc") > 0);
    CHECK(matchScore(L"Calculator", L"calc") > matchScore(L"My Calculator", L"calc"));
    CHECK_EQ(matchScore(L"Paint", L"word"), 0);
    auto s = findSettings(L"wallpaper", 5); REQUIRE(!s.empty()); CHECK_EQ(std::wstring(s[0]->uri), std::wstring(L"ms-settings:personalization-background"));
    CHECK(!installedApps().empty());
    CHECK(!programs::canEnd(4)); CHECK(!programs::canEnd(GetCurrentProcessId()));
    for (auto& p : programs::running()) if (iequals(p.name, L"csrss.exe") || iequals(p.name, L"winlogon.exe")) CHECK(!programs::canEnd(p.pid));
}
TEST(ending_a_program) {
    auto p = runProgram(join(knownFolder(FOLDERID_System), L"cmd.exe"), {L"/c", L"ping -n 30 127.0.0.1 >nul"}, CREATE_NO_WINDOW);
    REQUIRE(p);
    CHECK_OK(programs::end(GetProcessId(p->get())));
    CHECK_EQ(WaitForSingleObject(p->get(), 0), (DWORD)WAIT_OBJECT_0);
}
// The command that gets administrator rights, tried here without them on a program of our own.
TEST(ending_with_windows_own_tool) {
    auto odd = join(test::folder(), L"we & you (2) \x0645.exe"); CHECK_OK(writeFileAtomic(odd, *readFile(exePath()))); auto p = runProgram(odd, {L"--wait"}, CREATE_NO_WINDOW); REQUIRE(p); DWORD pid = GetProcessId(p->get());
    auto run = [](const programs::Command& c) { CHECK(isInside(c.tool, knownFolder(FOLDERID_System))); STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{}; auto line = quoteArg(c.tool) + L" " + c.args; CHECK(CreateProcessW(c.tool.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)); Handle h(pi.hProcess), t(pi.hThread); WaitForSingleObject(h.get(), 15000); };
    run(programs::endCommand(pid, L"other.exe")); CHECK_EQ(WaitForSingleObject(p->get(), 300), (DWORD)WAIT_TIMEOUT);   // the number belongs to another program by now
    run(programs::endCommand(pid, nameOf(odd))); CHECK_EQ(WaitForSingleObject(p->get(), 3000), (DWORD)WAIT_OBJECT_0); TerminateProcess(p->get(), 0);
}
