#include <initguid.h>
#include "IdentityProperties.h"
#include <cfgmgr32.h>
#include <propsys.h>
#include <objbase.h>
#include <devpkey.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <array>

namespace manager
{
namespace
{
std::wstring formatGuid(const GUID& guid)
{
    wchar_t text[39]{};
    return StringFromGUID2(guid, text, 39) ? text : L"";
}

std::wstring property(IPropertyStore* store, REFPROPERTYKEY key)
{
    PROPVARIANT value{};
    std::wstring text;
    if (SUCCEEDED(store->GetValue(key, &value)))
    {
        if (value.vt == VT_LPWSTR && value.pwszVal && wcsnlen_s(value.pwszVal, 2049) <= 2048)
            text = value.pwszVal;
        if (value.vt == VT_CLSID && value.puuid) text = formatGuid(*value.puuid);
    }
    PropVariantClear(&value);
    return text;
}

std::wstring instance(DEVINST node)
{
    wchar_t id[MAX_DEVICE_ID_LEN]{};
    return CM_Get_Device_IDW(node, id, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS ? id : L"";
}
}

DeviceIdentity readIdentity(IMMDevice* device)
{
    DeviceIdentity result;
    Microsoft::WRL::ComPtr<IPropertyStore> store;
    if (!device || FAILED(device->OpenPropertyStore(STGM_READ, store.GetAddressOf()))) return result;
    GUID guid{};
    const auto endpoint = property(store.Get(), PKEY_AudioEndpoint_GUID);
    if (!endpoint.empty() && SUCCEEDED(IIDFromString(endpoint.c_str(), &guid))) result.guid = formatGuid(guid);
    result.stable = property(store.Get(), PKEY_AudioEndpoint_StableId);
    result.container = property(store.Get(), PKEY_Device_ContainerId);
    auto id = property(store.Get(), PKEY_Device_InstanceId);
    DEVINST node{}, parent{};
    if (id.empty() || CM_Locate_DevNodeW(&node, id.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS ||
        CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) return result;
    result.parent = instance(parent);
    // Stop at the audio function / USB device. Never use a hub as the device identity.
    std::wstring compositeId;
    for (int depth = 0; depth < 5; ++depth)
    {
        const auto path = instance(parent);
        if (path.empty()) break;
        if (path.rfind(L"USB\\VID_", 0) == 0 || path.rfind(L"HDAUDIO\\", 0) == 0)
        {
            const auto separator = path.rfind(L'\\');
            const auto function = path.substr(0, separator);
            const auto mi = function.find(L"&MI_");
            if (result.interfaceId.empty()) result.interfaceId = function;
            if (mi != std::wstring::npos)
            {
                compositeId = function.substr(0, mi);
                DEVINST composite{};
                if (CM_Get_Parent(&composite, parent, 0) != CR_SUCCESS) break;
                parent = composite;
                continue;
            }
            if (!compositeId.empty() && function != compositeId) break;
            result.physical = path;
            DEVPROPTYPE type{};
            ULONG caps{}, bytes = sizeof(caps);
            if (CM_Get_DevNode_PropertyW(parent, &DEVPKEY_Device_Capabilities, &type,
                    reinterpret_cast<PBYTE>(&caps), &bytes, 0) == CR_SUCCESS && type == DEVPROP_TYPE_UINT32)
            {
                result.unique = (caps & CM_DEVCAP_UNIQUEID) ? L"1" : L"0";
                // Store an instance suffix only for a unique USB device, never infer a serial for an interface.
                if (result.unique == L"1" && path.rfind(L"USB\\VID_", 0) == 0 &&
                    path.find(L"&MI_") == std::wstring::npos && separator != std::wstring::npos)
                    result.serial = path.substr(separator + 1);
            }
            std::array<wchar_t, 2048> ids{};
            bytes = sizeof(ids);
            if (CM_Get_DevNode_PropertyW(parent, &DEVPKEY_Device_HardwareIds, &type,
                    reinterpret_cast<PBYTE>(ids.data()), &bytes, 0) == CR_SUCCESS &&
                type == DEVPROP_TYPE_STRING_LIST && ids.back() == 0)
            {
                const size_t length = bytes / sizeof(wchar_t);
                for (size_t pos = 0; pos < length && ids[pos]; )
                {
                    const auto count = wcsnlen_s(ids.data() + pos, length - pos);
                    if (count == length - pos) { result.hardware.clear(); break; }
                    if (!result.hardware.empty()) result.hardware += L'|';
                    result.hardware.append(ids.data() + pos, count);
                    pos += count + 1;
                }
            }
            break;
        }
        DEVINST ancestor{};
        if (CM_Get_Parent(&ancestor, parent, 0) != CR_SUCCESS) break;
        parent = ancestor;
    }
    return result;
}
}
