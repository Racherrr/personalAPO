#include <initguid.h>
#include "IdentityProperties.h"
#include <cfgmgr32.h>
#include <devicetopology.h>
#include <devpkey.h>
#include <functiondiscoverykeys_devpkey.h>
#include <objbase.h>
#include <propsys.h>
#include <setupapi.h>
#include <wrl/client.h>

#include <array>
#include <cwchar>
#include <memory>

namespace manager
{
namespace
{
using Microsoft::WRL::ComPtr;
using Diagnostics = std::vector<std::wstring>*;

void note(Diagnostics report, const wchar_t* operation, const std::wstring& reason)
{
    if (report && report->size() < 24) report->push_back(std::wstring(operation) + L" / " + reason);
}

void comNote(Diagnostics report, const wchar_t* operation, HRESULT hr)
{
    wchar_t code[11]{};
    swprintf_s(code, L"0x%08lX", static_cast<unsigned long>(hr));
    const auto label = hr == E_NOTIMPL || hr == HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) ? L"unsupported" :
        hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) ? L"unavailable" : L"query failed";
    note(report, operation, std::wstring(label) + L" (HRESULT " + code + L")");
}

void cmNote(Diagnostics report, const wchar_t* operation, CONFIGRET cr)
{
    const auto label = cr == CR_CALL_NOT_IMPLEMENTED ? L"unsupported" :
        cr == CR_NO_SUCH_VALUE ? L"unavailable" :
        cr == CR_NO_SUCH_DEVNODE || cr == CR_DEVICE_NOT_THERE ? L"node absent or changed" : L"query failed";
    note(report, operation, std::wstring(label) + L" (CONFIGRET " + std::to_wstring(cr) + L")");
}

std::wstring formatGuid(const GUID& guid)
{
    wchar_t text[39]{};
    return StringFromGUID2(guid, text, 39) ? text : L"";
}

std::wstring property(IPropertyStore* store, REFPROPERTYKEY key, const wchar_t* name, Diagnostics report, bool guid = false)
{
    PROPVARIANT value{};
    const auto hr = store->GetValue(key, &value);
    const auto clear = std::unique_ptr<PROPVARIANT, decltype(&PropVariantClear)>(&value, PropVariantClear);
    if (FAILED(hr)) { comNote(report, name, hr); return {}; }
    if (value.vt == VT_EMPTY) { note(report, name, L"unavailable (VT_EMPTY)"); return {}; }
    if (guid && value.vt == VT_CLSID && value.puuid) return formatGuid(*value.puuid);
    if (value.vt == VT_LPWSTR && value.pwszVal)
    {
        const auto length = wcsnlen_s(value.pwszVal, 2049);
        if (!length || length > 2048) { note(report, name, L"empty or oversized string"); return {}; }
        if (!guid) return {value.pwszVal, length};
        GUID parsed{};
        if (SUCCEEDED(IIDFromString(value.pwszVal, &parsed))) return formatGuid(parsed);
        note(report, name, L"invalid GUID");
        return {};
    }
    note(report, name, L"unexpected VARTYPE " + std::to_wstring(value.vt));
    return {};
}

std::wstring instance(DEVINST node, Diagnostics report)
{
    wchar_t id[MAX_DEVICE_ID_LEN]{};
    const auto cr = CM_Get_Device_IDW(node, id, MAX_DEVICE_ID_LEN, 0);
    if (cr != CR_SUCCESS) cmNote(report, L"CM_Get_Device_IDW", cr);
    return id;
}

bool locate(std::wstring id, DEVINST& node, Diagnostics report)
{
    if (id.empty()) return false;
    const auto cr = CM_Locate_DevNodeW(&node, id.data(), CM_LOCATE_DEVNODE_NORMAL);
    if (cr != CR_SUCCESS) { cmNote(report, L"CM_Locate_DevNodeW", cr); return false; }
    const auto actual = instance(node, report);
    if (!samePnpId(id, actual)) { note(report, L"PnP instance readback", L"conflicting instance ID"); return false; }
    return true;
}

bool parentOf(DEVINST child, DEVINST& parent, Diagnostics report)
{
    const auto cr = CM_Get_Parent(&parent, child, 0);
    if (cr == CR_SUCCESS && parent != child) return true;
    if (cr != CR_SUCCESS) cmNote(report, L"CM_Get_Parent", cr);
    else note(report, L"CM_Get_Parent", L"invalid self-parent");

    wchar_t id[MAX_DEVICE_ID_LEN]{};
    DEVPROPTYPE type{};
    ULONG bytes = sizeof(id);
    const auto propertyResult = CM_Get_DevNode_PropertyW(child, &DEVPKEY_Device_Parent, &type,
        reinterpret_cast<PBYTE>(id), &bytes, 0);
    if (propertyResult != CR_SUCCESS) { cmNote(report, L"Device Parent", propertyResult); return false; }
    if (type != DEVPROP_TYPE_STRING || bytes < sizeof(wchar_t) || bytes > sizeof(id) ||
        bytes % sizeof(wchar_t) || id[bytes / sizeof(wchar_t) - 1] != L'\0')
    {
        note(report, L"Device Parent", L"unexpected property type or size");
        return false;
    }
    return locate(id, parent, report) && parent != child;
}

// Microsoft documents the connected adapter ID as opaque. Resolve exactly the
// connected interface through SetupAPI, with the documented adapter IMMDevice
// property path available for topology IDs that are not interface paths.
bool topologyNode(IMMDevice* endpoint, DEVINST& node, Diagnostics report)
{
    ComPtr<IDeviceTopology> topology;
    auto hr = endpoint->Activate(__uuidof(IDeviceTopology), CLSCTX_INPROC_SERVER, nullptr,
        reinterpret_cast<void**>(topology.GetAddressOf()));
    if (FAILED(hr)) { comNote(report, L"Activate(IDeviceTopology)", hr); return false; }
    UINT count{};
    hr = topology->GetConnectorCount(&count);
    if (FAILED(hr)) { comNote(report, L"GetConnectorCount", hr); return false; }
    if (count != 1) { note(report, L"GetConnectorCount", L"no unique connector (" + std::to_wstring(count) + L")"); return false; }
    ComPtr<IConnector> connector;
    hr = topology->GetConnector(0, connector.GetAddressOf());
    if (FAILED(hr)) { comNote(report, L"GetConnector", hr); return false; }
    LPWSTR raw{};
    hr = connector->GetDeviceIdConnectedTo(&raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> adapterId(raw, CoTaskMemFree);
    if (FAILED(hr)) { comNote(report, L"GetDeviceIdConnectedTo", hr); return false; }
    if (!raw || !*raw) { note(report, L"GetDeviceIdConnectedTo", L"unavailable"); return false; }

    const auto set = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (set != INVALID_HANDLE_VALUE)
    {
        const std::unique_ptr<void, decltype(&SetupDiDestroyDeviceInfoList)> owned(set, SetupDiDestroyDeviceInfoList);
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize = sizeof(iface);
        if (SetupDiOpenDeviceInterfaceW(set, raw, 0, &iface))
        {
            // With a null detail buffer the documented sizing call also returns DevInfoData.
            SP_DEVINFO_DATA info{};
            info.cbSize = sizeof(info);
            DWORD required{};
            const auto sized = SetupDiGetDeviceInterfaceDetailW(set, &iface, nullptr, 0, &required, &info);
            const auto error = sized ? ERROR_SUCCESS : GetLastError();
            if (error == ERROR_INSUFFICIENT_BUFFER && required && !instance(info.DevInst, report).empty())
            {
                node = info.DevInst;
                note(report, L"PnP resolution", L"connected adapter via SetupAPI");
                return true;
            }
            note(report, L"SetupDiGetDeviceInterfaceDetailW", L"no usable owner (Win32 " + std::to_wstring(error) + L")");
        }
        else note(report, L"SetupDiOpenDeviceInterfaceW", L"query failed (Win32 " + std::to_wstring(GetLastError()) + L")");
    }
    else note(report, L"SetupDiCreateDeviceInfoList", L"query failed (Win32 " + std::to_wstring(GetLastError()) + L")");

    ComPtr<IMMDeviceEnumerator> enumerator;
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(enumerator.GetAddressOf()));
    if (FAILED(hr)) { comNote(report, L"Create MMDeviceEnumerator", hr); return false; }
    ComPtr<IMMDevice> adapter;
    hr = enumerator->GetDevice(raw, adapter.GetAddressOf());
    if (FAILED(hr)) { comNote(report, L"GetDevice(connected adapter)", hr); return false; }
    ComPtr<IPropertyStore> store;
    hr = adapter->OpenPropertyStore(STGM_READ, store.GetAddressOf());
    if (FAILED(hr)) { comNote(report, L"OpenPropertyStore(connected adapter)", hr); return false; }
    if (!locate(property(store.Get(), PKEY_Device_InstanceId, L"Adapter InstanceId", report), node, report)) return false;
    note(report, L"PnP resolution", L"connected adapter via Configuration Manager");
    return true;
}

void readHardware(DEVINST node, DeviceIdentity& result, Diagnostics report)
{
    DEVPROPTYPE type{};
    ULONG caps{}, bytes = sizeof(caps);
    auto cr = CM_Get_DevNode_PropertyW(node, &DEVPKEY_Device_Capabilities, &type,
        reinterpret_cast<PBYTE>(&caps), &bytes, 0);
    if (cr != CR_SUCCESS) cmNote(report, L"Device Capabilities", cr);
    else if (type != DEVPROP_TYPE_UINT32 || bytes != sizeof(caps)) note(report, L"Device Capabilities", L"unexpected property type or size");
    else result.unique = (caps & CM_DEVCAP_UNIQUEID) ? L"1" : L"0";

    std::array<wchar_t, 2048> ids{};
    bytes = sizeof(ids);
    cr = CM_Get_DevNode_PropertyW(node, &DEVPKEY_Device_HardwareIds, &type,
        reinterpret_cast<PBYTE>(ids.data()), &bytes, 0);
    if (cr != CR_SUCCESS) { cmNote(report, L"Hardware IDs", cr); return; }
    const size_t length = bytes / sizeof(wchar_t);
    if (type != DEVPROP_TYPE_STRING_LIST || bytes % sizeof(wchar_t) || length < 2 ||
        length > ids.size() || ids[length - 1] || ids[length - 2])
    {
        note(report, L"Hardware IDs", L"unexpected property type or size");
        return;
    }
    for (size_t pos = 0; pos < length && ids[pos]; )
    {
        const auto count = wcsnlen_s(ids.data() + pos, length - pos);
        if (!result.hardware.empty()) result.hardware += L'|';
        result.hardware.append(ids.data() + pos, count);
        pos += count + 1;
    }
}

void readAdapter(DEVINST node, DeviceIdentity& result, Diagnostics report)
{
    const auto id = instance(node, report);
    const auto function = pnpFunction(id);
    if (function.empty() || pnpPrefix(id, L"SWD\\") || pnpPrefix(id, L"USB\\ROOT_HUB") ||
        pnpPrefix(id, L"HTREE\\"))
    {
        note(report, L"Audio adapter", L"physical node unavailable");
        return;
    }
    std::array<wchar_t, 128> service{};
    DEVPROPTYPE type{};
    ULONG bytes = sizeof(service);
    const auto cr = CM_Get_DevNode_PropertyW(node, &DEVPKEY_Device_Service, &type,
        reinterpret_cast<PBYTE>(service.data()), &bytes, 0);
    const bool readableService = cr == CR_SUCCESS && type == DEVPROP_TYPE_STRING && bytes >= sizeof(wchar_t) &&
        bytes <= sizeof(service) && bytes % sizeof(wchar_t) == 0 && service[bytes / sizeof(wchar_t) - 1] == L'\0';
    if (cr != CR_SUCCESS) cmNote(report, L"Device Service", cr);
    else if (!readableService) note(report, L"Device Service", L"unexpected property type or size");
    if ((readableService &&
        (samePnpId(service.data(), L"USBHUB") || samePnpId(service.data(), L"USBHUB3"))) ||
        (pnpPrefix(id, L"USB\\") && (!readableService || !service[0])))
    {
        note(report, L"Audio adapter", L"USB hub or unverified USB function");
        return;
    }
    result.interfaceId = function;
    auto physical = node;
    result.physical = id;
    const auto composite = usbCompositeFunction(function);
    DEVINST parent{};
    if (!composite.empty() && parentOf(node, parent, report))
    {
        const auto parentId = instance(parent, report);
        if (samePnpId(composite, pnpFunction(parentId)))
        {
            physical = parent;
            result.physical = parentId;
        }
        else note(report, L"USB composite parent", L"parent does not match the adapter function");
    }
    readHardware(physical, result, report);
    // Preserve the existing receipt format. This is a diagnostic suffix, not a uniqueness claim.
    if (result.unique == L"1" && pnpPrefix(result.physical, L"USB\\VID_") &&
        usbCompositeFunction(pnpFunction(result.physical)).empty())
        result.serial = result.physical.substr(result.physical.rfind(L'\\') + 1);
}
}

std::wstring readIdentityGuid(IMMDevice* device)
{
    ComPtr<IPropertyStore> store;
    return device && SUCCEEDED(device->OpenPropertyStore(STGM_READ, store.GetAddressOf())) ?
        property(store.Get(), PKEY_AudioEndpoint_GUID, L"Endpoint GUID", nullptr, true) : std::wstring{};
}

DeviceIdentity readIdentity(IMMDevice* device, Diagnostics report)
{
    DeviceIdentity result;
    if (!device) return result;
    ComPtr<IPropertyStore> store;
    const auto hr = device->OpenPropertyStore(STGM_READ, store.GetAddressOf());
    if (FAILED(hr)) { comNote(report, L"OpenPropertyStore", hr); return result; }
    result.guid = property(store.Get(), PKEY_AudioEndpoint_GUID, L"Endpoint GUID", report, true);
    result.stable = property(store.Get(), PKEY_AudioEndpoint_StableId, L"Stable ID", report);
    result.container = property(store.Get(), PKEY_Device_ContainerId, L"Container ID", report, true);
    if (result.guid.empty()) return result;

    DEVINST node{}, adapter{};
    const auto id = property(store.Get(), PKEY_Device_InstanceId, L"Endpoint InstanceId", report);
    if (locate(id, node, report) && parentOf(node, adapter, report))
    {
        result.parent = instance(adapter, report);
        if (!result.parent.empty())
        {
            note(report, L"PnP resolution", L"endpoint InstanceId via Configuration Manager");
            constexpr GUID mediaClass{0x4d36e96c, 0xe325, 0x11ce, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};
            GUID actual{};
            DEVPROPTYPE type{};
            ULONG bytes = sizeof(actual);
            const auto cr = CM_Get_DevNode_PropertyW(adapter, &DEVPKEY_Device_ClassGuid, &type,
                reinterpret_cast<PBYTE>(&actual), &bytes, 0);
            if (cr != CR_SUCCESS) cmNote(report, L"Parent ClassGuid", cr);
            else if (type == DEVPROP_TYPE_GUID && bytes == sizeof(actual) && IsEqualGUID(actual, mediaClass))
                readAdapter(adapter, result, report);
            else note(report, L"Parent ClassGuid", L"parent is not a Media class adapter");
        }
    }
    if (result.physical.empty() && topologyNode(device, adapter, report))
        readAdapter(adapter, result, report);
    return result;
}
}
