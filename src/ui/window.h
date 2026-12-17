// Window base class and themed native controls. Controls stay real Windows buttons, edits and lists, so the keyboard,
// screen readers and right-to-left input keep working; only their painting is ours.
#pragma once
#include "canvas.h"
#include "core/config.h"
#include <commctrl.h>
#include <mutex>
#include <optional>
namespace wc::ui {

struct Palette {
    Color window, panel, control, hot, border, text, dim, accent, onAccent, danger, good, warn, selection;
    bool dark = false, contrast = false;
};
Palette currentPalette(const std::wstring& appearance);   // "system", "light" or "dark"; contrast themes always win

// Lets worker threads run code on a window's thread. Safe to use after the window is gone.
class Dispatcher {
public:
    void post(std::function<void()> fn);
private:
    friend class Window;
    std::mutex m_; HWND hwnd_ = nullptr; std::vector<std::function<void()>> queue_;
};

enum class Button { Normal, Accent, Danger, Flat, Toggle, Tab };   // Toggle and Tab are check boxes with another look

class Window {
public:
    virtual ~Window();
    HWND hwnd() const { return h_; }
    float scale() const { return scale_; }
    int px(float v) const { return (int)std::lround(v * scale_); }
    float dip(int v) const { return (float)v / scale_; }
    Rect client() const;
    std::shared_ptr<Dispatcher> dispatcher() const { return dispatcher_; }
    const Palette& colors() const { return colors_; }
protected:
    Window();
    // Sizes in 1/96 inch. Remembers nothing by itself; placement is centred on the monitor with the mouse.
    bool create(const wchar_t* title, DWORD style, DWORD ex, float w, float h, HWND owner = nullptr);
    bool createAt(const wchar_t* title, DWORD style, DWORD ex, const RECT& px, HWND parent);
    virtual LRESULT handle(UINT m, WPARAM w, LPARAM l);   // call the base for everything not used
    virtual void layout() {}                              // size, DPI or look changed
    virtual void paint(Canvas& c) { (void)c; }
    virtual void command(int id, int code, HWND from) { (void)id; (void)code; (void)from; }
    virtual void settingsChanged() {}
    virtual void quitAsked() { PostMessageW(h_, WM_CLOSE, 0, 0); }   // when WinCore is updated, removed or closed as a whole
    virtual bool key(UINT vk) { (void)vk; return false; }  // before the focused control sees it
    virtual std::optional<LRESULT> notify(NMHDR* n) { (void)n; return {}; }

    HWND button(int id, const wchar_t* text, Button kind = Button::Normal, wchar_t glyph = 0, const wchar_t* tip = nullptr);
    HWND edit(int id, const wchar_t* hint, DWORD style = ES_AUTOHSCROLL);
    HWND list(int id, DWORD style, std::initializer_list<std::pair<const wchar_t*, float>> columns);
    HWND label(int id, const wchar_t* text, bool dim = false);
    void place(HWND c, const Rect& r) const;              // 1/96 inch
    void stretchColumn(HWND list, int column, float least, bool tight = false) const;   // gives one column the room the others leave; tight: keeps none for a scroll bar that is not there
    void onPanel(HWND button) { buttons_[button].panel = true; }   // it stands on a "panel" area, not on the window colour
    void show(HWND c, bool on) const { ShowWindow(c, on ? SW_SHOWNA : SW_HIDE); }
    void tip(HWND c, const wchar_t* text);
    void appear(bool quiet) const;                        // quiet: without taking the keyboard, for screenshots
    void repaint() const { InvalidateRect(h_, nullptr, FALSE); }
    void applyLook();
    bool checked(HWND c) const { return SendMessageW(c, BM_GETCHECK, 0, 0) == BST_CHECKED; }
    void check(HWND c, bool on) const { SendMessageW(c, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }

    HWND h_ = nullptr; float scale_ = 1; Palette colors_; Canvas canvas_;
    Color background_; bool ownBackground_ = false;       // set when a window is not plain "window" colour
private:
    friend int loop();
    friend bool preTranslate(MSG& m);
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l);
    struct Info { Button kind; wchar_t glyph; bool panel = false; };
    std::unordered_map<HWND, Info> buttons_; std::unordered_map<HWND, bool> labels_; std::vector<HWND> edits_, lists_;
    HWND tips_ = nullptr, lastFocus_ = nullptr; HFONT font_ = nullptr; HBRUSH back_ = nullptr, panel_ = nullptr; Canvas small_;
    std::shared_ptr<Dispatcher> dispatcher_ = std::make_shared<Dispatcher>();
    LRESULT drawButton(NMCUSTOMDRAW* d); LRESULT drawHeader(NMCUSTOMDRAW* d);
    void makeFonts();
};

// Starts a WinCore window program: hardening, COM, controls, then the message loop until quit.
// close runs before COM and drawing are shut down.
int runApp(const std::wstring& program, const std::function<bool()>& open, const std::function<void()>& close = {});
int loop();

std::wstring textOf(HWND c);
void setText(HWND c, const std::wstring& s);              // only when different, so nothing flickers
enum class Answer { Cancel, First, Second };
// A standard Windows question. Escape and closing always mean Cancel.
Answer question(HWND owner, const std::wstring& title, const std::wstring& text, const std::wstring& first, const std::wstring& second = {}, bool warning = false);
void tell(HWND owner, const std::wstring& title, const std::wstring& text, bool error = false);

struct Hotkey { UINT modifiers = 0, vk = 0; };
std::optional<Hotkey> parseHotkey(std::wstring_view text);   // "Ctrl+Alt+F"; needs at least one of Ctrl, Alt, Win
std::optional<std::wstring> pickFolder(HWND owner, const std::wstring& title);
std::optional<std::wstring> pickFile(HWND owner, const std::wstring& title, const wchar_t* kind, const wchar_t* ending, const std::wstring& saveAs = {});   // saveAs: a name for a new file, else an existing one is picked
void copyText(HWND owner, const std::wstring& s);
// Virtual lists: the window keeps the rows, the control only asks for what is on screen.
void setRows(HWND list, int count, bool keepPlace = true);
std::vector<int> selectedRows(HWND list);
void selectRow(HWND list, int row);
void sortArrow(HWND list, int column, bool descending);
void giveText(NMLVDISPINFOW* d, const std::wstring& s);
int menu(HWND owner, POINT at, const std::vector<std::pair<int, std::wstring>>& items, const std::vector<int>& checked = {}, const std::vector<int>& disabled = {});   // empty text: a line
}
