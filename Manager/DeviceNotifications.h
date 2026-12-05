#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <string>

namespace manager
{
class Notifications;

// Owned by the Manager message thread. The callback posts a coalesced mask.
class DeviceNotifications
{
public:
    static constexpr UINT message = WM_APP + 1;
    DeviceNotifications();
    ~DeviceNotifications();
    DeviceNotifications(const DeviceNotifications&) = delete;
    DeviceNotifications& operator=(const DeviceNotifications&) = delete;
    std::wstring start(HWND window);
    void stop();
    bool active() const;
    unsigned takeChanges();
    IMMDeviceEnumerator* enumerator() const { return enumerator_.Get(); }

private:
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator_;
    Microsoft::WRL::ComPtr<Notifications> notifications_;
};
}
