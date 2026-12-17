// Volume, battery and clock for the bar.
#pragma once
#include "core/win.h"
#include <wrl/client.h>
struct IMMDeviceEnumerator; struct IAudioEndpointVolume;
namespace wc::bar {
class Volume {                                    // follows the standard playback device
public:
    explicit Volume(std::function<void()> changed);   // called on another thread
    ~Volume();
    Volume(const Volume&) = delete; Volume& operator=(const Volume&) = delete;
    bool available(); int percent(); bool muted();
    void step(int percent); void toggleMute();
private:
    struct Events; Microsoft::WRL::ComPtr<Events> events_; Microsoft::WRL::ComPtr<IMMDeviceEnumerator> list_; Microsoft::WRL::ComPtr<IAudioEndpointVolume> device_; void open(); void close();
};
struct Battery { bool present = false, charging = false; int percent = 0; };
Battery battery();
std::wstring clockText(bool seconds);
std::wstring dateText(bool complete);
}
