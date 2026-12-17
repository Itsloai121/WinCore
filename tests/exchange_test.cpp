#include "test.h"
#include "apps/files/exchange.h"
#include "core/fs.h"
#include "core/text.h"
using namespace wc;
TEST(drag_and_drop_rules) {
    (void)OleInitialize(nullptr); ScopeExit done([] { OleUninitialize(); });
    auto f = test::folder(), a = join(f, L"a\x0645.txt"), sub = join(f, L"sub"); CHECK_OK(writeFileAtomic(a, "1")); CHECK_OK(makeFolders(sub));
    CHECK(!dataFor({join(f, L"missing")})); auto d = dataFor({a, sub}); REQUIRE(d);
    std::wstring target, got; Incoming in; int drops = 0; auto* t = new DropTarget(nullptr, [&](POINT) { return target; }, [&](Incoming i, std::wstring to) { in = std::move(i); got = to; ++drops; });
    const DWORD all = DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK; auto over = [&](IDataObject* x, DWORD keys, std::wstring to, DWORD allowed) { target = std::move(to); DWORD e = allowed; t->DragEnter(x, keys, {}, &e); e = allowed; t->DragOver(keys, {}, &e); return e; };
    auto one = dataFor({a}); REQUIRE(one);
    CHECK_EQ(over(one.Get(), 0, sub, all), (DWORD)DROPEFFECT_MOVE); CHECK_EQ(over(one.Get(), MK_CONTROL, sub, all), (DWORD)DROPEFFECT_COPY); CHECK_EQ(over(one.Get(), 0, sub, DROPEFFECT_COPY), (DWORD)DROPEFFECT_COPY);
    CHECK_EQ(over(one.Get(), 0, L"", all), (DWORD)DROPEFFECT_NONE); CHECK_EQ(over(one.Get(), 0, f, all), (DWORD)DROPEFFECT_NONE); CHECK_EQ(over(one.Get(), MK_CONTROL, f, all), (DWORD)DROPEFFECT_COPY);   // where it already is: only copying makes sense
    CHECK_EQ(over(d.Get(), 0, join(sub, L"deeper"), all), (DWORD)DROPEFFECT_NONE);                                                             // a folder into itself
    over(one.Get(), 0, sub, all); DWORD e = all; t->Drop(one.Get(), 0, {}, &e); CHECK_EQ(drops, 1); CHECK_EQ(got, sub); CHECK(in.move); REQUIRE(in.paths.size() == 1); CHECK(iequals(in.paths[0], a)); CHECK_EQ(e, (DWORD)DROPEFFECT_NONE);   // the source must not delete anything: the copy is not done yet
    t->Release();
}
