#include "DeviceNotifications.h"
#include <objbase.h>

#include <atomic>
#include <new>

namespace manager
{
namespace
{
enum Change : unsigned { Added = 1, Removed = 2, State = 4, Default = 8, Property = 16 };
}

class Notifications final : public IMMNotificationClient
{
public:
    explicit Notifications(HWND window) : window_(window) {}

    void detach() { window_.store(nullptr); }
    unsigned takeChanges() { return pending_.exchange(0); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override
    {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(IMMNotificationClient)) return E_NOINTERFACE;
        *result = static_cast<IMMNotificationClient*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG count = --references_;
        if (count == 0) delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return queue(Added); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return queue(Removed); }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return queue(State); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
    {
        return (flow == eRender || flow == eCapture) && role == eMultimedia ? queue(Default) : S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return queue(Property); }

private:
    HRESULT queue(unsigned change)
    {
        const HWND window = window_.load();
        if (window && pending_.fetch_or(change) == 0 && !PostMessageW(window, DeviceNotifications::message, 0, 0))
            pending_.exchange(0);
        return S_OK;
    }

    std::atomic<ULONG> references_{1};
    std::atomic<HWND> window_;
    std::atomic<unsigned> pending_{0};
};

DeviceNotifications::DeviceNotifications() = default;
DeviceNotifications::~DeviceNotifications() { stop(); }

std::wstring DeviceNotifications::start(HWND window)
{
    stop();
    auto result = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(enumerator_.GetAddressOf()));
    if (FAILED(result)) return L"Core Audio 열기 실패 (HRESULT " + std::to_wstring(result) + L")";

    auto* callback = new (std::nothrow) Notifications(window);
    if (!callback) return L"장치 알림 초기화에 필요한 메모리 할당 실패";
    notifications_.Attach(callback);
    result = enumerator_->RegisterEndpointNotificationCallback(callback);
    if (FAILED(result))
    {
        callback->detach();
        notifications_.Reset();
        return L"장치 알림 등록 실패 (HRESULT " + std::to_wstring(result) + L")";
    }
    return {};
}

void DeviceNotifications::stop()
{
    if (notifications_)
    {
        notifications_.Get()->detach();
        enumerator_->UnregisterEndpointNotificationCallback(notifications_.Get());
        notifications_.Reset();
    }
    enumerator_.Reset();
}

bool DeviceNotifications::active() const { return notifications_.Get() != nullptr; }

unsigned DeviceNotifications::takeChanges()
{
    return notifications_ ? notifications_->takeChanges() : 0;
}
}
