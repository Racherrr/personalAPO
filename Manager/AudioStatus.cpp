#include "AudioStatus.h"

#include "../helpers/RegistryHelper.h"

#include <objbase.h>
#include <propsys.h>
#include <wrl/client.h>
#include <cwchar>

namespace
{
using Microsoft::WRL::ComPtr;
constexpr PROPERTYKEY FriendlyName{{0xa45c254e,0xdf1c,0x4efd,{0xa8,0x02,0x67,0xd1,0x46,0xa8,0x50,0xe0}},14};

enum class Presence { found, missing, unknown };

Presence presence(LSTATUS result)
{
    if (result == ERROR_SUCCESS) return Presence::found;
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) return Presence::missing;
    return Presence::unknown;
}

const wchar_t* label(Presence state)
{
    switch (state)
    {
    case Presence::found: return L"확인됨";
    case Presence::missing: return L"없음";
    default: return L"확인할 수 없음";
    }
}

std::wstring guidText(const GUID& guid)
{
    wchar_t buffer[39]{};
    StringFromGUID2(guid, buffer, ARRAYSIZE(buffer));
    return buffer;
}

Presence checkKey(const std::wstring& path)
{
    HKEY key{};
    const auto result = RegOpenKeyExW(HKEY_CLASSES_ROOT, path.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key);
    if (key) RegCloseKey(key);
    return presence(result);
}

std::wstring readDeviceProperty(IMMDevice* device, const PROPERTYKEY& key)
{
    ComPtr<IPropertyStore> store;
    if (FAILED(device->OpenPropertyStore(STGM_READ, store.GetAddressOf()))) return {};
    PROPVARIANT value{};
    const HRESULT result = store->GetValue(key, &value);
    const std::wstring text = SUCCEEDED(result) && value.vt == VT_LPWSTR && value.pwszVal ? value.pwszVal : L"";
    PropVariantClear(&value);
    return text;
}

const wchar_t* stateLabel(DWORD state)
{
    switch (state)
    {
    case DEVICE_STATE_ACTIVE: return L"활성";
    case DEVICE_STATE_DISABLED: return L"사용 안 함";
    case DEVICE_STATE_NOTPRESENT: return L"없음";
    case DEVICE_STATE_UNPLUGGED: return L"연결 해제";
    default: return L"상태 미확인";
    }
}

// DeviceAPOInfo.cpp uses the same endpoint GUID property and legacy/modern FX slots.
Presence checkEndpointBinding(IMMDevice* device)
{
    if (!device) return Presence::unknown;
    constexpr PROPERTYKEY endpointGuidKey{{0x1da5d803, 0xd492, 0x4edd, {0x8c,0x23,0xe0,0xc0,0xff,0xee,0x7f,0x0e}},4};
    const auto endpointText = readDeviceProperty(device, endpointGuidKey);
    GUID endpointGuid{};
    if (endpointText.empty() || FAILED(IIDFromString(endpointText.c_str(), &endpointGuid))) return Presence::unknown;
    const std::wstring path = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render\\"
        + guidText(endpointGuid) + L"\\FxProperties";
    constexpr int slots[]{1,2,5,6,7,13,14,15};
    const auto pre = guidText(EQUALIZERAPO_PRE_MIX_GUID);
    const auto post = guidText(EQUALIZERAPO_POST_MIX_GUID);
    bool unknown = false;
    for (int slot : slots)
    {
        const std::wstring name = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d}," + std::to_wstring(slot);
        wchar_t buffer[1024]{};
        DWORD size = sizeof(buffer);
        const auto result = RegGetValueW(HKEY_LOCAL_MACHINE, path.c_str(), name.c_str(),
            RRF_RT_REG_SZ | RRF_RT_REG_MULTI_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buffer, &size);
        if (presence(result) == Presence::unknown) unknown = true;
        if (result != ERROR_SUCCESS) continue;
        const auto end = buffer + size / sizeof(wchar_t);
        for (const wchar_t* value = buffer; value < end && *value; value += wcslen(value) + 1)
        {
            if (_wcsicmp(value, pre.c_str()) == 0 || _wcsicmp(value, post.c_str()) == 0)
                return Presence::found;
        }
    }
    return unknown ? Presence::unknown : Presence::missing;
}

std::wstring configStatus()
{
    wchar_t path[32768]{};
    DWORD size = sizeof(path);
    const auto result = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", L"ConfigPath",
        RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, path, &size);
    if (result != ERROR_SUCCESS) return label(presence(result));
    std::wstring file(path);
    if (file.empty()) return L"경로 없음";
    // Keep automatic file checks on local drives.
    if (file.size() < 3 || file[1] != L':' || (file[2] != L'\\' && file[2] != L'/')) return L"경로 확인 제한";
    const auto drive = GetDriveTypeW(file.substr(0, 3).c_str());
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE && drive != DRIVE_RAMDISK) return L"경로 확인 제한";
    if (file.back() != L'\\' && file.back() != L'/') file += L'\\';
    file += L"config.txt";
    const DWORD attributes = GetFileAttributesW(file.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return label(presence(GetLastError()));
    return attributes & FILE_ATTRIBUTE_DIRECTORY ? L"파일 없음" : L"파일 존재 (내용 미검증)";
}
}

std::wstring manager::readAudioStatus(IMMDeviceEnumerator* enumerator)
{
    std::wstring text;
    ComPtr<IMMDevice> defaultDevice;
    if (enumerator)
    {
        const HRESULT result = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, defaultDevice.GetAddressOf());
        if (SUCCEEDED(result))
        {
            const auto name = readDeviceProperty(defaultDevice.Get(), FriendlyName);
            text = L"기본 출력(멀티미디어): " + (name.empty() ? std::wstring(L"이름 미확인") : name);
        }
        else text = result == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) ? L"기본 출력(멀티미디어): 없음" : L"기본 출력(멀티미디어): 확인할 수 없음";
        ComPtr<IMMDeviceCollection> outputs;
        UINT count{};
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATEMASK_ALL, outputs.GetAddressOf())) &&
            SUCCEEDED(outputs->GetCount(&count)))
        {
            text += L"\n\n출력 장치 (" + std::to_wstring(count) + L")";
            for (UINT i = 0; i < count; ++i)
            {
                ComPtr<IMMDevice> device;
                if (FAILED(outputs->Item(i, device.GetAddressOf()))) { text += L"\n  장치 정보 확인 실패"; continue; }
                const auto name = readDeviceProperty(device.Get(), FriendlyName);
                DWORD state{};
                const auto stateText = SUCCEEDED(device->GetState(&state)) ? stateLabel(state) : L"상태 미확인";
                text += L"\n  " + (name.empty() ? std::wstring(L"이름 미확인") : name) + L" (" + stateText + L")";
            }
        }
        else text += L"\n출력 장치 목록 확인 실패";
    }
    else text = L"Core Audio 상태를 확인할 수 없음";

    const auto appendRegistration = [&](const wchar_t* name, const GUID& guid)
    {
        const auto id = guidText(guid);
        text += std::wstring(L"\n") + name + L" APO 키: " +
            label(checkKey(L"AudioEngine\\AudioProcessingObjects\\" + id)) + L" / COM 서버 키: " +
            label(checkKey(L"CLSID\\" + id + L"\\InprocServer32"));
    };
    text += L"\n";
    appendRegistration(L"Pre-mix", EQUALIZERAPO_PRE_MIX_GUID);
    appendRegistration(L"Post-mix", EQUALIZERAPO_POST_MIX_GUID);
    text += std::wstring(L"\n기본 출력의 APO 슬롯 연결: ") + label(checkEndpointBinding(defaultDevice.Get()));
    text += L"\nconfig.txt: " + configStatus();
    text += L"\n\n실제 음향 처리 상태: 미검증";
    return text;
}
