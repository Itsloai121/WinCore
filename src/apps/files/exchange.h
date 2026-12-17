// Files going in and out of the window: clipboard and drag-and-drop in the formats Explorer uses, and the question that
// appears when a name is taken.
#pragma once
#include "engine/files/copy.h"
#include "ui/window.h"
#include <shldisp.h>
#include <shlobj.h>
namespace wc {
ui::ComPtr<IDataObject> dataFor(const std::vector<std::wstring>& paths);          // the same object Explorer hands out
Status putOnClipboard(const std::vector<std::wstring>& paths, bool cut);
struct Incoming { std::vector<std::wstring> paths; bool move = false; };
Incoming fromClipboard();
void clearClipboard();
bool sameDrive(const std::wstring& a, const std::wstring& b);

class DropTarget : public IDropTarget {
public:
    // where: the folder under this screen point, empty when nothing can be dropped there. drop: does the work.
    DropTarget(HWND h, std::function<std::wstring(POINT)> where, std::function<void(Incoming, std::wstring)> drop) : hwnd_(h), where_(std::move(where)), drop_(std::move(drop)) {}
    IFACEMETHODIMP QueryInterface(REFIID id, void** out) override { if (id == IID_IUnknown || id == IID_IDropTarget) { *out = static_cast<IDropTarget*>(this); AddRef(); return S_OK; } *out = nullptr; return E_NOINTERFACE; }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    IFACEMETHODIMP_(ULONG) Release() override { ULONG n = --refs_; if (!n) delete this; return n; }
    IFACEMETHODIMP DragEnter(IDataObject* d, DWORD keys, POINTL p, DWORD* effect) override;
    IFACEMETHODIMP DragOver(DWORD keys, POINTL p, DWORD* effect) override;
    IFACEMETHODIMP DragLeave() override { paths_.clear(); if (helper_) helper_->DragLeave(); return S_OK; }
    IFACEMETHODIMP Drop(IDataObject* d, DWORD keys, POINTL p, DWORD* effect) override;
private:
    virtual ~DropTarget() = default;
    ULONG refs_ = 1; HWND hwnd_; std::function<std::wstring(POINT)> where_; std::function<void(Incoming, std::wstring)> drop_; std::vector<std::wstring> paths_; ui::ComPtr<IDropTargetHelper> helper_;
    DWORD choose(DWORD keys, POINTL p, DWORD allowed, std::wstring* folder = nullptr) const;
};
files::Conflict askConflict(HWND owner, const std::wstring& from, const std::wstring& to, bool& forAll);
}
