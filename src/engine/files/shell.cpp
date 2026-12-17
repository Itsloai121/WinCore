#include "shell.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <format>
namespace wc::files {
using Microsoft::WRL::ComPtr;
std::wstring protectedReason(const std::wstring& raw) {
    if (trim(raw).empty()) return L"The path is empty";
    auto p = fullPath(raw);
    if (parentOf(p).empty()) return L"This is a whole drive";
    if (isInside(p, knownFolder(FOLDERID_Windows))) return L"This belongs to Windows";
    for (auto& id : {FOLDERID_ProgramFiles, FOLDERID_ProgramFilesX86, FOLDERID_ProgramData, FOLDERID_UserProfiles, FOLDERID_Profile, FOLDERID_Public, FOLDERID_LocalAppData, FOLDERID_RoamingAppData,
                     FOLDERID_Desktop, FOLDERID_Documents, FOLDERID_Downloads, FOLDERID_Pictures, FOLDERID_Music, FOLDERID_Videos}) {
        auto k = knownFolder(id);
        if (!k.empty() && isInside(k, p)) return L"Windows and your programs need this folder";   // the folder itself, or one above it
    }
    for (auto* n : {L"System Volume Information", L"$Recycle.Bin", L"Recovery", L"Boot", L"EFI", L"pagefile.sys", L"swapfile.sys", L"hiberfil.sys", L"bootmgr"})
        if (parentOf(parentOf(p)).empty() && iequals(nameOf(p), n)) return L"This belongs to Windows";
    return {};
}
Status mayRemove(const std::vector<std::wstring>& paths) {
    if (paths.empty()) return failWith(L"Nothing is selected");
    for (auto& p : paths) if (auto why = protectedReason(p); !why.empty()) return failWith(why + L": " + p);
    return {};
}
// Collects what Windows really did, item by item.
class Sink : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IFileOperationProgressSink> {
public:
    std::vector<std::wstring>* done = nullptr; HRESULT last = S_OK;
    IFACEMETHODIMP StartOperations() override { return S_OK; }
    IFACEMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
    IFACEMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT r, IShellItem*) override { if (FAILED(r)) last = r; return S_OK; }
    IFACEMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT r, IShellItem*) override { if (FAILED(r)) last = r; return S_OK; }
    IFACEMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT r, IShellItem*) override { if (FAILED(r)) last = r; return S_OK; }
    IFACEMETHODIMP PreDeleteItem(DWORD, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PostDeleteItem(DWORD, IShellItem* i, HRESULT r, IShellItem*) override {
        if (FAILED(r)) last = r;
        ComMem p; if (done && SUCCEEDED(r) && i && SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, p.put())) && !exists(p.get())) done->push_back(p.get());
        return S_OK;
    }
    IFACEMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
    IFACEMETHODIMP ResetTimer() override { return S_OK; }
    IFACEMETHODIMP PauseTimer() override { return S_OK; }
    IFACEMETHODIMP ResumeTimer() override { return S_OK; }
};
static Result<bool> perform(HWND owner, DWORD flags, std::vector<std::wstring>* done, const std::function<HRESULT(IFileOperation*)>& fill) {
    ComPtr<IFileOperation> op;
    if (HRESULT r = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op)); FAILED(r)) return fail(L"Windows' file service did not start", (DWORD)r);
    auto sink = Microsoft::WRL::Make<Sink>(); sink->done = done; DWORD cookie = 0;
    op->SetOwnerWindow(owner); op->SetOperationFlags(flags | FOFX_SHOWELEVATIONPROMPT); op->Advise(sink.Get(), &cookie);
    if (HRESULT r = fill(op.Get()); FAILED(r)) return fail(L"Windows could not find the item", (DWORD)r);
    HRESULT r = op->PerformOperations(); BOOL aborted = FALSE; op->GetAnyOperationsAborted(&aborted); op->Unadvise(cookie);
    if (r == HRESULT_FROM_WIN32(ERROR_CANCELLED) || r == COPYENGINE_E_USER_CANCELLED) return true;
    if (FAILED(r)) return fail(L"Windows could not finish", (DWORD)r);
    if (FAILED(sink->last) && !aborted) return fail(L"Windows could not finish", (DWORD)sink->last);
    return (bool)aborted;
}
static HRESULT item(const std::wstring& p, ComPtr<IShellItem>& i) { return SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(&i)); }
Result<Recycled> recycle(HWND owner, const std::vector<std::wstring>& paths) {
    if (auto ok = mayRemove(paths); !ok) return std::unexpected(ok.error());
    Recycled out;
    // FOFX_RECYCLEONDELETE never falls back to deleting for good by itself; FOF_WANTNUKEWARNING makes Windows ask when an item is too big for the bin.
    auto r = perform(owner, FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOFX_RECYCLEONDELETE, &out.done, [&](IFileOperation* op) {
        for (auto& p : paths) { ComPtr<IShellItem> i; HRESULT h = item(p, i); if (FAILED(h)) return h; h = op->DeleteItem(i.Get(), nullptr); if (FAILED(h)) return h; }
        return S_OK; });
    if (!r) return std::unexpected(r.error());
    out.cancelled = *r; logInfo(L"{} of {} items moved to the Recycle Bin", out.done.size(), paths.size());
    return out;
}
Result<std::wstring> newFolder(HWND owner, const std::wstring& parent) {
    auto p = freeName(join(parent, L"New folder"));
    if (CreateDirectoryW(longPath(p).c_str(), nullptr)) return p;
    if (DWORD e = GetLastError(); e != ERROR_ACCESS_DENIED || !owner) return fail(L"The folder could not be made", e);
    auto r = perform(owner, FOF_ALLOWUNDO, nullptr, [&](IFileOperation* op) { ComPtr<IShellItem> i; HRESULT h = item(parent, i); return FAILED(h) ? h : op->NewItem(i.Get(), FILE_ATTRIBUTE_DIRECTORY, nameOf(p).c_str(), nullptr, nullptr); });   // Windows asks for administrator rights
    if (!r) return std::unexpected(r.error());
    if (!exists(p)) return failWith(L"No folder was made");
    return p;
}
Status rename(HWND owner, const std::wstring& path, const std::wstring& to) {
    if (auto why = badName(to); !why.empty()) return failWith(why);
    if (auto why = protectedReason(path); !why.empty()) return failWith(why);
    auto r = perform(owner, FOF_ALLOWUNDO | (owner ? 0 : FOF_NO_UI), nullptr, [&](IFileOperation* op) { ComPtr<IShellItem> i; HRESULT h = item(path, i); return FAILED(h) ? h : op->RenameItem(i.Get(), to.c_str(), nullptr); });
    if (!r) return std::unexpected(r.error());
    return {};
}
Status copyWithWindows(HWND owner, const std::vector<std::wstring>& from, const std::wstring& to, bool move) {
    if (move) if (auto ok = mayRemove(from); !ok) return ok;
    auto r = perform(owner, FOF_ALLOWUNDO | (owner ? 0 : FOF_NO_UI), nullptr, [&](IFileOperation* op) {
        ComPtr<IShellItem> d; HRESULT h = item(to, d);
        for (auto& p : from) { if (FAILED(h)) break; ComPtr<IShellItem> i; h = item(p, i); if (SUCCEEDED(h)) h = move ? op->MoveItem(i.Get(), d.Get(), nullptr, nullptr) : op->CopyItem(i.Get(), d.Get(), nullptr, nullptr); }
        return h; });
    if (!r) return std::unexpected(r.error());
    return {};
}
std::wstring badName(const std::wstring& n) {
    if (trim(n).empty()) return L"The name is empty";
    if (n.size() > 255) return L"The name is longer than 255 characters";
    if (n.find_first_of(L"<>:\"/\\|?*") != n.npos) return L"A name cannot contain  < > : \" / \\ | ? *";
    for (wchar_t c : n) if (c < 32) return L"The name contains an invisible character";
    if (n.back() == L'.' || n.back() == L' ') return L"A name cannot end with a dot or a space";
    auto base = lower(n.substr(0, n.find(L'.')));
    for (auto* r : {L"con", L"prn", L"aux", L"nul"}) if (base == r) return L"Windows reserves this name";
    if (base.size() == 4 && (base.starts_with(L"com") || base.starts_with(L"lpt")) && base[3] >= L'1' && base[3] <= L'9') return L"Windows reserves this name";
    return {};
}
std::wstring freeName(const std::wstring& path) {
    if (!exists(path)) return path;
    auto dir = parentOf(path), n = nameOf(path); size_t dot = isFolder(path) ? n.npos : n.rfind(L'.'); if (dot == 0) dot = n.npos;
    auto base = n.substr(0, dot), ext = dot == n.npos ? L"" : n.substr(dot);
    for (int i = 2;; ++i) if (auto p = join(dir, std::format(L"{} ({}){}", base, i, ext)); !exists(p)) return p;
}
}
