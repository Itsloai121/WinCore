#include "status.h"
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/implements.h>
#include <algorithm>
#include <atomic>
#include <cmath>
namespace wc::bar {
struct Volume::Events : Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IAudioEndpointVolumeCallback, IMMNotificationClient> {
    std::function<void()> changed; std::atomic<bool> other{false};
    IFACEMETHODIMP OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override { changed(); return S_OK; }
    IFACEMETHODIMP OnDefaultDeviceChanged(EDataFlow f, ERole r, LPCWSTR) override { if (f == eRender && r == eConsole) { other = true; changed(); } return S_OK; }
    IFACEMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; } IFACEMETHODIMP OnDeviceAdded(LPCWSTR) override { return S_OK; } IFACEMETHODIMP OnDeviceRemoved(LPCWSTR) override { return S_OK; } IFACEMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};
Volume::Volume(std::function<void()> changed) : events_(Microsoft::WRL::Make<Events>()) { events_->changed = std::move(changed); if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&list_)))) list_->RegisterEndpointNotificationCallback(events_.Get()); open(); }
Volume::~Volume() { close(); if (list_) list_->UnregisterEndpointNotificationCallback(events_.Get()); }
void Volume::open() { events_->other = false; Microsoft::WRL::ComPtr<IMMDevice> d; if (list_ && SUCCEEDED(list_->GetDefaultAudioEndpoint(eRender, eConsole, &d)) && SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(device_.GetAddressOf())))) device_->RegisterControlChangeNotify(events_.Get()); }
void Volume::close() { if (device_) device_->UnregisterControlChangeNotify(events_.Get()); device_.Reset(); }
bool Volume::available() { if (events_->other) { close(); open(); } return device_ != nullptr; }
int Volume::percent() { float v = 0; return available() && SUCCEEDED(device_->GetMasterVolumeLevelScalar(&v)) ? (int)std::lround(v * 100) : 0; }
bool Volume::muted() { BOOL m = FALSE; return available() && SUCCEEDED(device_->GetMute(&m)) && m; }
void Volume::step(int p) { if (available()) { device_->SetMasterVolumeLevelScalar((float)std::clamp(percent() + p, 0, 100) / 100, nullptr); if (p > 0) device_->SetMute(FALSE, nullptr); } }
void Volume::toggleMute() { if (available()) device_->SetMute(!muted(), nullptr); }
Battery battery() { SYSTEM_POWER_STATUS s{}; if (!GetSystemPowerStatus(&s) || (s.BatteryFlag & 128) || s.BatteryFlag == 255 || s.BatteryLifePercent > 100) return {}; return {true, s.ACLineStatus == 1, s.BatteryLifePercent}; }
std::wstring clockText(bool seconds) { wchar_t t[80]; return GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, seconds ? 0 : TIME_NOSECONDS, nullptr, nullptr, t, 80) ? t : L""; }
std::wstring dateText(bool complete) { wchar_t t[120]; return GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, complete ? DATE_LONGDATE : DATE_SHORTDATE, nullptr, nullptr, t, 120, nullptr) ? t : L""; }
}
