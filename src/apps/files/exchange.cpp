#include "exchange.h"
#include "core/fs.h"
#include "core/text.h"
#include <shellapi.h>
#include <format>
namespace wc {
using ui::ComPtr;
static CLIPFORMAT effectFormat() { static const auto f = (CLIPFORMAT)RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT); return f; }
ComPtr<IDataObject> dataFor(const std::vector<std::wstring>& paths) {
    std::vector<PIDLIST_ABSOLUTE> ids; for (auto& p : paths) { PIDLIST_ABSOLUTE i = nullptr; if (SUCCEEDED(SHParseDisplayName(p.c_str(), nullptr, &i, 0, nullptr)) && i) ids.push_back(i); }
    ComPtr<IShellItemArray> a; ComPtr<IDataObject> d;
    if (!ids.empty() && SUCCEEDED(SHCreateShellItemArrayFromIDLists((UINT)ids.size(), const_cast<PCIDLIST_ABSOLUTE*>(ids.data()), &a))) a->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&d));
    for (auto i : ids) CoTaskMemFree(i);
    return d;
}
Status putOnClipboard(const std::vector<std::wstring>& paths, bool cut) {
    auto d = dataFor(paths); if (!d) return failWith(L"These items cannot be copied");
    if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD))) {
        *static_cast<DWORD*>(GlobalLock(g)) = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY | DROPEFFECT_LINK; GlobalUnlock(g);
        FORMATETC f{effectFormat(), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; STGMEDIUM m{}; m.tymed = TYMED_HGLOBAL; m.hGlobal = g;
        if (FAILED(d->SetData(&f, &m, TRUE))) GlobalFree(g);
    }
    if (HRESULT r = OleSetClipboard(d.Get()); FAILED(r)) return fail(L"Another program is using the clipboard", (DWORD)r);
    OleFlushClipboard();   // stays available after this window closes
    return {};
}
static std::vector<std::wstring> pathsIn(IDataObject* d) {
    std::vector<std::wstring> v; FORMATETC f{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; STGMEDIUM m{};
    if (!d || FAILED(d->GetData(&f, &m))) return v;
    auto h = static_cast<HDROP>(m.hGlobal);
    for (UINT i = 0, n = DragQueryFileW(h, 0xFFFFFFFF, nullptr, 0); i < n; ++i) { std::wstring s((size_t)DragQueryFileW(h, i, nullptr, 0) + 1, 0); s.resize(DragQueryFileW(h, i, s.data(), (UINT)s.size())); v.push_back(std::move(s)); }
    ReleaseStgMedium(&m); return v;
}
Incoming fromClipboard() {
    Incoming in; ComPtr<IDataObject> d; if (FAILED(OleGetClipboard(&d))) return in;
    in.paths = pathsIn(d.Get()); FORMATETC f{effectFormat(), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; STGMEDIUM m{};
    if (SUCCEEDED(d->GetData(&f, &m))) { if (auto* e = static_cast<DWORD*>(GlobalLock(m.hGlobal))) { in.move = *e & DROPEFFECT_MOVE; GlobalUnlock(m.hGlobal); } ReleaseStgMedium(&m); }
    return in;
}
void clearClipboard() { OleSetClipboard(nullptr); }
bool sameDrive(const std::wstring& a, const std::wstring& b) {
    auto vol = [](const std::wstring& p) { wchar_t v[1024]{}; GetVolumePathNameW(p.c_str(), v, 1024); return std::wstring(v); };
    return iequals(vol(a), vol(b));
}
DWORD DropTarget::choose(DWORD keys, POINTL p, DWORD allowed, std::wstring* folder) const {
    if (paths_.empty()) return DROPEFFECT_NONE;
    auto to = where_({p.x, p.y}); if (folder) *folder = to;
    if (to.empty()) return DROPEFFECT_NONE;
    for (auto& f : paths_) if (isInside(to, f)) return DROPEFFECT_NONE;   // a folder onto itself
    DWORD want = keys & MK_CONTROL ? DROPEFFECT_COPY : keys & MK_SHIFT ? DROPEFFECT_MOVE : sameDrive(paths_[0], to) ? DROPEFFECT_MOVE : DROPEFFECT_COPY;   // the rules Explorer uses
    if (want == DROPEFFECT_MOVE && iequals(parentOf(paths_[0]), to)) return DROPEFFECT_NONE;
    return allowed & want ? want : allowed & DROPEFFECT_COPY;
}
HRESULT DropTarget::DragEnter(IDataObject* d, DWORD keys, POINTL p, DWORD* e) {
    paths_ = pathsIn(d); *e = choose(keys, p, *e); if (!helper_) CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&helper_));
    POINT q{p.x, p.y}; if (helper_) helper_->DragEnter(hwnd_, d, &q, *e); return S_OK;
}
HRESULT DropTarget::DragOver(DWORD keys, POINTL p, DWORD* e) { *e = choose(keys, p, *e); POINT q{p.x, p.y}; if (helper_) helper_->DragOver(&q, *e); return S_OK; }
HRESULT DropTarget::Drop(IDataObject* d, DWORD keys, POINTL p, DWORD* e) {
    std::wstring to; *e = choose(keys, p, *e, &to); POINT q{p.x, p.y}; if (helper_) helper_->Drop(d, &q, *e);
    if (*e != DROPEFFECT_NONE) drop_({std::move(paths_), *e == DROPEFFECT_MOVE}, to);
    paths_.clear();
    if (*e == DROPEFFECT_MOVE) *e = DROPEFFECT_NONE;   // we remove the originals ourselves, after the copies are safe
    return S_OK;
}
files::Conflict askConflict(HWND owner, const std::wstring& from, const std::wstring& to, bool& forAll) {
    auto info = [](const std::wstring& p) { WIN32_FILE_ATTRIBUTE_DATA a{}; return GetFileAttributesExW(longPath(p).c_str(), GetFileExInfoStandard, &a) ? std::format(L"{}, changed {}", formatBytes((uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow), formatTime(a.ftLastWriteTime)) : std::wstring(L"in an archive"); };
    auto title = std::format(L"\"{}\" is already there", nameOf(to)), text = std::format(L"New:  {}\nAlready there:  {}\n\n{}", info(from), info(to), parentOf(to));
    const TASKDIALOG_BUTTON b[] = {{101, L"Keep both\nThe new one gets a number behind its name"}, {102, L"Replace\nThe one already there is overwritten"}, {103, L"Skip this file"}};
    TASKDIALOGCONFIG c{sizeof c}; c.hwndParent = owner; c.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW; c.dwCommonButtons = TDCBF_CANCEL_BUTTON; c.pszWindowTitle = L"WinCore";
    c.pszMainInstruction = title.c_str(); c.pszContent = text.c_str(); c.pButtons = b; c.cButtons = 3; c.nDefaultButton = 101; c.pszVerificationText = L"Do the same for all other files";
    int r = 0; BOOL all = FALSE; if (FAILED(TaskDialogIndirect(&c, &r, nullptr, &all))) return files::Conflict::Skip;
    forAll = all; return r == 101 ? files::Conflict::KeepBoth : r == 102 ? files::Conflict::Replace : r == 103 ? files::Conflict::Skip : files::Conflict::Stop;
}
}
