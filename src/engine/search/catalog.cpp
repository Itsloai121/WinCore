#include "catalog.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/system.h"
#include "core/text.h"
#include <psapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwctype>
namespace wc::search {
using Microsoft::WRL::ComPtr;

const std::vector<Setting>& settings() {
    static const std::vector<Setting> s = {
        {L"Display", L"ms-settings:display", L"screen resolution brightness scale monitor"}, {L"Night light", L"ms-settings:nightlight", L"blue light warm colour"},
        {L"Sound", L"ms-settings:sound", L"volume speaker microphone audio"}, {L"Volume mixer", L"ms-settings:apps-volume", L"app volume sound"},
        {L"Notifications", L"ms-settings:notifications", L"alerts do not disturb"}, {L"Focus", L"ms-settings:quiethours", L"do not disturb quiet"},
        {L"Power & battery", L"ms-settings:powersleep", L"sleep energy plan saver"}, {L"Storage", L"ms-settings:storagesense", L"disk space cleanup"},
        {L"Multitasking", L"ms-settings:multitasking", L"snap desktops alt tab"}, {L"Clipboard", L"ms-settings:clipboard", L"copy history"},
        {L"About this PC", L"ms-settings:about", L"system version name specs ram"}, {L"Bluetooth & devices", L"ms-settings:bluetooth", L"pair headphones"},
        {L"Printers & scanners", L"ms-settings:printers", L"print"}, {L"Mouse", L"ms-settings:mousetouchpad", L"pointer speed scroll"},
        {L"Touchpad", L"ms-settings:devices-touchpad", L"gestures"}, {L"Typing", L"ms-settings:typing", L"keyboard autocorrect"}, {L"AutoPlay", L"ms-settings:autoplay", L"usb drive"},
        {L"USB", L"ms-settings:usb", L"devices"}, {L"Network status", L"ms-settings:network-status", L"internet connection"}, {L"Wi-Fi", L"ms-settings:network-wifi", L"wireless internet"},
        {L"Ethernet", L"ms-settings:network-ethernet", L"cable lan"}, {L"VPN", L"ms-settings:network-vpn", L"private network"}, {L"Proxy", L"ms-settings:network-proxy", L"internet"},
        {L"Mobile hotspot", L"ms-settings:network-mobilehotspot", L"share internet"}, {L"Airplane mode", L"ms-settings:network-airplanemode", L"wireless off"},
        {L"Personalization", L"ms-settings:personalization", L"look theme"}, {L"Background", L"ms-settings:personalization-background", L"wallpaper desktop picture"},
        {L"Colors", L"ms-settings:colors", L"dark mode light accent"}, {L"Lock screen", L"ms-settings:lockscreen", L"picture"}, {L"Themes", L"ms-settings:themes", L"look"},
        {L"Fonts", L"ms-settings:fonts", L"typeface"}, {L"Start", L"ms-settings:personalization-start", L"menu layout"}, {L"Taskbar", L"ms-settings:taskbar", L"icons hide auto"},
        {L"Installed apps", L"ms-settings:appsfeatures", L"uninstall remove programs"}, {L"Default apps", L"ms-settings:defaultapps", L"open with browser"},
        {L"Startup apps", L"ms-settings:startupapps", L"boot autostart"}, {L"Your info", L"ms-settings:yourinfo", L"account picture"},
        {L"Sign-in options", L"ms-settings:signinoptions", L"password pin fingerprint hello"}, {L"Family & other users", L"ms-settings:otherusers", L"accounts"},
        {L"Date & time", L"ms-settings:dateandtime", L"clock zone"}, {L"Language & region", L"ms-settings:regionlanguage", L"keyboard translate country"},
        {L"Game Mode", L"ms-settings:gaming-gamemode", L"play"}, {L"Captures", L"ms-settings:gaming-gamedvr", L"record screen"},
        {L"Accessibility: text size", L"ms-settings:easeofaccess-display", L"bigger font"}, {L"Magnifier", L"ms-settings:easeofaccess-magnifier", L"zoom"},
        {L"Narrator", L"ms-settings:easeofaccess-narrator", L"screen reader speech"}, {L"Contrast themes", L"ms-settings:easeofaccess-highcontrast", L"high contrast"},
        {L"Privacy", L"ms-settings:privacy", L"permissions"}, {L"Camera privacy", L"ms-settings:privacy-webcam", L"permission webcam"},
        {L"Microphone privacy", L"ms-settings:privacy-microphone", L"permission"}, {L"Location privacy", L"ms-settings:privacy-location", L"gps permission"},
        {L"Windows Update", L"ms-settings:windowsupdate", L"updates patch"}, {L"Windows Security", L"windowsdefender:", L"antivirus defender firewall virus"},
        {L"Recovery", L"ms-settings:recovery", L"reset pc go back"}, {L"Troubleshoot", L"ms-settings:troubleshoot", L"fix problem"}, {L"Activation", L"ms-settings:activation", L"licence key"},
        {L"For developers", L"ms-settings:developers", L"developer mode"}};
    return s;
}
int matchScore(std::wstring_view name, std::wstring_view text) {
    if (text.empty()) return 0;
    auto n = lower(name);
    size_t at = n.find(text);
    if (at != std::wstring::npos) {
        if (n.size() == text.size()) return 1000;
        if (at == 0) return 800 - (int)std::min<size_t>(n.size(), 100);
        if (!iswalnum(n[at - 1])) return 600 - (int)std::min<size_t>(n.size(), 100);
        return text.size() >= 3 ? 300 - (int)std::min<size_t>(n.size(), 100) : 0;
    }
    std::wstring initials;   // "vsc" finds "Visual Studio Code"
    for (size_t i = 0; i < n.size(); ++i) if (iswalnum(n[i]) && (i == 0 || !iswalnum(n[i - 1]))) initials += n[i];
    return text.size() >= 2 && initials.starts_with(text) ? 500 : 0;
}
template <class T, class F> static std::vector<const T*> best(const std::vector<T>& all, size_t max, F score) {
    std::vector<std::pair<int, const T*>> v;
    for (auto& a : all) if (int s = score(a)) v.emplace_back(s, &a);
    std::ranges::stable_sort(v, [](auto& a, auto& b) { return a.first > b.first; });
    std::vector<const T*> r; for (auto& [s, p] : v) if (r.size() < max) r.push_back(p);
    return r;
}
std::vector<const Setting*> findSettings(std::wstring_view t, size_t max) {
    auto text = lower(trim(t));
    return best(settings(), max, [&](const Setting& s) {
        int n = matchScore(s.name, text);
        if (!n && text.size() >= 3) for (auto& w : split(s.words, L' ')) if (w.starts_with(text)) n = 250;
        return n; });
}
std::vector<App> installedApps() {
    std::vector<App> v; ComPtr<IShellItem> folder; ComPtr<IEnumShellItems> e;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder))) || FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&e)))) return v;
    for (ComPtr<IShellItem> i; e->Next(1, i.ReleaseAndGetAddressOf(), nullptr) == S_OK;) {
        ComMem name, id;
        if (SUCCEEDED(i->GetDisplayName(SIGDN_NORMALDISPLAY, name.put())) && SUCCEEDED(i->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, id.put()))) v.push_back({name.get(), id.get()});
    }
    return v;
}
std::vector<const App*> findApps(const std::vector<App>& apps, std::wstring_view t, size_t max) { auto text = lower(trim(t)); return best(apps, max, [&](const App& a) { return matchScore(a.name, text); }); }
Status startApp(const std::wstring& id) { return openWithShell(L"shell:AppsFolder\\" + id); }

std::vector<Program> runningPrograms() {
    std::vector<Program> v;
    Handle s(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W e{sizeof e};
    if (!s) return v;
    for (BOOL ok = Process32FirstW(s.get(), &e); ok; ok = Process32NextW(s.get(), &e)) {
        Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID));
        if (!p) continue;
        wchar_t path[1024]; DWORD n = 1024; PROCESS_MEMORY_COUNTERS m{};
        GetProcessMemoryInfo(p.get(), &m, sizeof m);
        v.push_back({e.th32ProcessID, e.szExeFile, QueryFullProcessImageNameW(p.get(), 0, path, &n) ? path : L"", m.WorkingSetSize});
    }
    return v;
}
Status canEnd(DWORD pid) {
    if (pid <= 4) return failWith(L"This is part of Windows");
    if (pid == GetCurrentProcessId()) return failWith(L"This is the program you are using");
    Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!p) return fail(L"Windows does not allow access to this program");
    BOOL critical = FALSE;
    if (!IsProcessCritical(p.get(), &critical) || critical) return failWith(L"Windows would stop working without this program");
    PROCESS_PROTECTION_LEVEL_INFORMATION prot{};
    if (GetProcessInformation(p.get(), ProcessProtectionLevelInfo, &prot, sizeof prot) && prot.ProtectionLevel != PROTECTION_LEVEL_NONE) return failWith(L"Windows protects this program (often security software)");
    wchar_t path[1024]; DWORD n = 1024;
    if (QueryFullProcessImageNameW(p.get(), 0, path, &n)) {
        static const wchar_t* keep[] = {L"csrss.exe", L"wininit.exe", L"winlogon.exe", L"services.exe", L"lsass.exe", L"smss.exe", L"svchost.exe", L"dwm.exe", L"fontdrvhost.exe", L"sihost.exe"};
        for (auto* k : keep) if (iequals(nameOf(path), k) && isInside(path, knownFolder(FOLDERID_Windows))) return failWith(L"This is part of Windows");
    }
    return {};
}
Status endProgram(DWORD pid) {
    if (auto r = canEnd(pid); !r) return r;
    Handle p(OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid));
    if (!p || !TerminateProcess(p.get(), 1)) return fail(L"The program could not be ended");
    WaitForSingleObject(p.get(), 3000);
    logInfo(L"Ended program {}", pid);
    return {};
}
}
