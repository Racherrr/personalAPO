// Instantiate SDK property keys in this translation unit.
#include <initguid.h>
#include "AudioStatus.h"
#include "SlotRepair.h"

#include "../helpers/RegistryHelper.h"

#include <objbase.h>
#include <propsys.h>
#include <wrl/client.h>
#include <cwchar>
#include <memory>
#include <type_traits>
#include <utility>
#include <functiondiscoverykeys_devpkey.h>

namespace
{
using Microsoft::WRL::ComPtr;

using manager::Presence;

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

Presence checkKey(const std::wstring& path, bool machineOnly)
{
    HKEY key{};
    const auto result = RegOpenKeyExW(machineOnly ? HKEY_LOCAL_MACHINE : HKEY_CLASSES_ROOT,
        (machineOnly ? L"SOFTWARE\\Classes\\" + path : path).c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key);
    if (key) RegCloseKey(key);
    return presence(result);
}

std::wstring hresultText(HRESULT result)
{
    wchar_t text[11]{};
    swprintf_s(text, L"0x%08lX", static_cast<unsigned long>(result));
    return text;
}

struct PropertyValue
{
    PROPVARIANT value{};
    ~PropertyValue() { PropVariantClear(&value); }
};

std::wstring readDeviceProperty(IMMDevice* device, const PROPERTYKEY& key, std::wstring* error = nullptr)
{
    ComPtr<IPropertyStore> store;
    HRESULT result = device->OpenPropertyStore(STGM_READ, store.GetAddressOf());
    if (FAILED(result))
    {
        if (error) *error = L"OpenPropertyStore 실패: " + hresultText(result);
        return {};
    }
    PropertyValue property;
    result = store->GetValue(key, &property.value);
    if (FAILED(result))
    {
        if (error) *error = L"GetValue 실패: " + hresultText(result);
        return {};
    }
    if (property.value.vt != VT_LPWSTR)
    {
        if (error) *error = L"GetValue의 VARTYPE " + std::to_wstring(property.value.vt) + L" (예상 VT_LPWSTR)";
        return {};
    }
    if (!property.value.pwszVal || !*property.value.pwszVal)
    {
        if (error) *error = L"GetValue가 빈 문자열을 반환함";
        return {};
    }
    return property.value.pwszVal;
}

std::wstring deviceId(IMMDevice* device, HRESULT& result)
{
    LPWSTR value{};
    result = device->GetId(&value);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, CoTaskMemFree);
    return SUCCEEDED(result) && value ? value : L"";
}

}

std::wstring manager::endpointRegistryPath(IMMDevice* device, Direction direction)
{
    const auto text = readDeviceProperty(device, PKEY_AudioEndpoint_GUID);
    GUID guid{};
    if (text.empty() || FAILED(IIDFromString(text.c_str(), &guid))) return {};
    return std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\")
        + (direction == Direction::input ? L"Capture\\" : L"Render\\") + guidText(guid);
}

std::wstring manager::fxValueName(unsigned index)
{
    return L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d}," + std::to_wstring(FxSlots[index]);
}

std::wstring manager::apoSlotGuid(unsigned index)
{
    return guidText(index == 0 || index == 2 ? EQUALIZERAPO_PRE_MIX_GUID : EQUALIZERAPO_POST_MIX_GUID);
}

namespace
{
bool missing(HKEY key, unsigned index)
{
    return RegQueryValueExW(key, manager::fxValueName(index).c_str(), nullptr, nullptr, nullptr, nullptr) == ERROR_FILE_NOT_FOUND;
}

bool matches(HKEY key, unsigned index)
{
    const auto guid = manager::apoSlotGuid(index);
    wchar_t value[39]{};
    DWORD size = sizeof(value);
    return RegGetValueW(key, nullptr, manager::fxValueName(index).c_str(), RRF_RT_REG_SZ,
        nullptr, value, &size) == ERROR_SUCCESS && _wcsicmp(guid.c_str(), value) == 0 &&
        size == (guid.size() + 1) * sizeof(wchar_t);
}

}

bool manager::verifySlots(HKEY key, unsigned mask)
{
    if (!key) return false;
    for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
        if ((mask & (1U << i)) ? !matches(key, i) : !missing(key, i)) return false;
    return true;
}

bool manager::compatible(HKEY key, unsigned mask)
{
    DWORD flags{}, size = sizeof(flags);
    const auto enabled = RegGetValueW(key, nullptr, L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5",
        RRF_RT_REG_DWORD, nullptr, &flags, &size);
    if (enabled != ERROR_FILE_NOT_FOUND && (enabled != ERROR_SUCCESS || flags != 0)) return false;
    for (unsigned i = 2; i <= 4; ++i)
    {
        if (!(mask & (1U << i))) continue;
        const auto name = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b}," + std::to_wstring(FxSlots[i]);
        wchar_t modes[1024]{};
        size = sizeof(modes);
        if (RegGetValueW(key, nullptr, name.c_str(), RRF_RT_REG_MULTI_SZ, nullptr, modes, &size) != ERROR_SUCCESS ||
            !modes[0]) return false;
        bool defaultMode = false;
        const size_t count = size / sizeof(wchar_t);
        for (size_t pos = 0; pos < count && modes[pos]; )
        {
            const auto length = wcsnlen_s(modes + pos, count - pos);
            if (length == count - pos) return false;
            if (_wcsicmp(modes + pos, L"{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}") == 0) defaultMode = true;
            pos += length + 1;
        }
        if (!defaultMode) return false;
    }
    return true;
}

bool manager::hasInstallHistory(const std::wstring& endpointPath)
{
    const auto path = L"SOFTWARE\\EqualizerAPO\\Child APOs" + endpointPath.substr(endpointPath.rfind(L'\\'));
    wchar_t version[8]{};
    DWORD size = sizeof(version);
    return RegGetValueW(HKEY_LOCAL_MACHINE, path.c_str(), L"Version", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
        nullptr, version, &size) == ERROR_SUCCESS && wcscmp(version, L"2") == 0;
}

bool manager::eligible(IMMDevice* device, Direction direction)
{
    DWORD state{};
    ComPtr<IMMEndpoint> endpoint;
    EDataFlow flow{};
    return SUCCEEDED(device->GetState(&state)) && state == DEVICE_STATE_ACTIVE &&
        SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(endpoint.GetAddressOf()))) &&
        SUCCEEDED(endpoint->GetDataFlow(&flow)) && flow == (direction == Direction::input ? eCapture : eRender);
}

const wchar_t* manager::previewSlotRepair(IMMDeviceEnumerator* enumerator, const Target& target)
{
    ComPtr<IMMDevice> device;
    if (!enumerator || FAILED(enumerator->GetDevice(target.id.c_str(), device.GetAddressOf())) ||
        !eligible(device.Get(), target.direction)) return L"활성 장치 또는 방향 확인 실패";
    const auto path = endpointRegistryPath(device.Get(), target.direction);
    if (path.empty() || !hasInstallHistory(path)) return L"장치의 기존 설치 기록 확인 실패";
    HKEY raw{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (path + L"\\FxProperties").c_str(), 0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) return L"FX 키 조회 실패 또는 키 없음";
    const std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> key(raw, RegCloseKey);
    if (!verifySlots(key.get(), 0)) return L"기존 FX 슬롯 값 또는 조회 실패";
    if (!compatible(key.get(), target.observedSlots)) return L"향상 기능 또는 처리 모드 확인 실패";
    return nullptr;
}

namespace
{
Presence checkEndpointBinding(IMMDevice* device, EDataFlow flow, unsigned& observed, bool& emptySlots, std::wstring& guid)
{
    using namespace manager;
    const auto direction = flow == eCapture ? Direction::input : Direction::output;
    const auto path = endpointRegistryPath(device, direction);
    if (path.empty()) return Presence::unknown;
    guid = path.substr(path.rfind(L'\\') + 1);
    HKEY handle{};
    const auto opened = RegOpenKeyExW(HKEY_LOCAL_MACHINE, (path + L"\\FxProperties").c_str(),
        0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &handle);
    const std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> key(handle, RegCloseKey);
    if (opened != ERROR_SUCCESS) return presence(opened);
    const auto pre = apoSlotGuid(0);
    const auto post = apoSlotGuid(1);
    bool unknown = false, found = false, ambiguous = false;
    unsigned mask = 0;
    bool allAbsent = true;
    for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
    {
        DWORD type{}, size{};
        wchar_t buffer[1024]{};
        size = sizeof(buffer);
        const auto result = RegGetValueW(key.get(), nullptr, fxValueName(i).c_str(),
            RRF_RT_REG_SZ | RRF_RT_REG_MULTI_SZ, &type, buffer, &size);
        if (result != ERROR_FILE_NOT_FOUND) allAbsent = false;
        if (presence(result) == Presence::unknown) unknown = true;
        if (result != ERROR_SUCCESS) continue;
        const auto end = buffer + size / sizeof(wchar_t);
        for (const wchar_t* value = buffer; value < end && *value; value += wcslen(value) + 1)
        {
            if (_wcsicmp(value, pre.c_str()) && _wcsicmp(value, post.c_str())) continue;
            found = true;
            if (i >= 5 || type != REG_SZ || _wcsicmp(value, apoSlotGuid(i).c_str())) ambiguous = true;
            else mask |= 1U << i;
        }
    }
    emptySlots = allAbsent;
    if (!unknown && !ambiguous && knownMode(mask, direction == Direction::input)) observed = mask;
    return found ? Presence::found : (unknown ? Presence::unknown : Presence::missing);
}

std::wstring configStatus(Presence& state, std::wstring& configFile)
{
    wchar_t path[32768]{};
    DWORD size = sizeof(path);
    const auto result = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", L"ConfigPath",
        RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, path, &size);
    if (result != ERROR_SUCCESS) { state = presence(result); return label(state); }
    std::wstring file(path);
    if (file.empty()) { state = Presence::missing; return L"경로 없음"; }
    // Keep automatic file checks on local drives.
    if (file.size() < 3 || file[1] != L':' || (file[2] != L'\\' && file[2] != L'/')) return L"경로 확인 제한";
    const auto drive = GetDriveTypeW(file.substr(0, 3).c_str());
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE && drive != DRIVE_RAMDISK) return L"경로 확인 제한";
    if (file.back() != L'\\' && file.back() != L'/') file += L'\\';
    file += L"config.txt";
    configFile = file;
    const DWORD attributes = GetFileAttributesW(file.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) { state = presence(GetLastError()); return label(state); }
    state = attributes & FILE_ATTRIBUTE_DIRECTORY ? Presence::missing : Presence::found;
    return state == Presence::missing ? L"파일 없음" : L"파일 존재 (내용 미검증)";
}

template<class Note>
manager::EndpointList readEndpoints(IMMDeviceEnumerator& enumerator, EDataFlow flow, Note note)
{
    manager::EndpointList list;
    const std::wstring direction = flow == eCapture ? L"입력" : L"출력";
    ComPtr<IMMDevice> defaultDevice;
    const auto defaultResult = enumerator.GetDefaultAudioEndpoint(flow, eMultimedia, defaultDevice.GetAddressOf());
    std::wstring defaultId;
    if (SUCCEEDED(defaultResult))
    {
        HRESULT result{};
        defaultId = deviceId(defaultDevice.Get(), result);
        if (defaultId.empty()) note(direction + L" 기본 장치 GetId 실패 또는 빈 ID: " + hresultText(result));
    }
    else if (defaultResult == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) list.defaultId = L"";
    else note(direction + L" GetDefaultAudioEndpoint 실패: " + hresultText(defaultResult));

    ComPtr<IMMDeviceCollection> devices;
    auto result = enumerator.EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, devices.GetAddressOf());
    UINT count{};
    if (SUCCEEDED(result)) result = devices->GetCount(&count);
    if (FAILED(result))
    {
        note(direction + L" EnumAudioEndpoints 또는 GetCount 실패: " + hresultText(result));
        return list;
    }
    list.complete = true;
    for (UINT i = 0; i < count; ++i)
    {
        const auto context = L"활성 " + direction + L" #" + std::to_wstring(i + 1);
        ComPtr<IMMDevice> device;
        result = devices->Item(i, device.GetAddressOf());
        if (FAILED(result))
        {
            note(context + L" Item 실패: " + hresultText(result));
            list.complete = false;
            continue;
        }
        DWORD state{};
        result = device->GetState(&state);
        if (FAILED(result))
        {
            note(context + L" GetState 실패: " + hresultText(result));
            list.complete = false;
            continue;
        }
        if (state != DEVICE_STATE_ACTIVE) continue;
        auto id = deviceId(device.Get(), result);
        if (id.empty())
        {
            note(context + L" GetId 실패 또는 빈 ID: " + hresultText(result));
            list.complete = false;
            continue;
        }

        std::wstring error;
        auto name = readDeviceProperty(device.Get(), PKEY_Device_FriendlyName, &error);
        if (name.empty()) note(context + L" PKEY_Device_FriendlyName: " + error);
        if (!defaultId.empty() && id == defaultId) list.defaultId = id;
        unsigned observed{};
        bool emptySlots{};
        std::wstring guid;
        const auto binding = checkEndpointBinding(device.Get(), flow, observed, emptySlots, guid);
        list.active.push_back({std::move(id), std::move(name), binding, observed, emptySlots, std::move(guid)});
    }
    return list;
}

void appendEndpoints(std::wstring& text, const manager::EndpointList& list, const wchar_t* direction)
{
    text += std::wstring(L"활성 ") + direction + L" 장치 (" + std::to_wstring(list.active.size()) + L")";
    if (!list.complete) text += L" · 일부 또는 전체 조회 실패";
    std::wstring otherEntries;
    for (const auto& device : list.active)
    {
        const bool isDefault = list.defaultId && *list.defaultId == device.id;
        const wchar_t* binding = device.apoBinding == Presence::found ? L"연결 확인" : label(device.apoBinding);
        std::wstring row = L"\n  " + (device.name.empty() ? std::wstring(L"이름 미확인") : device.name)
            + (isDefault ? L" (기본 · 멀티미디어)" : L"") + L" | APO 슬롯: " + binding;
        if (isDefault) text += row;
        else otherEntries += row;
    }
    text += otherEntries;
    if (!list.defaultId) text += L"\n  기본 장치를 확인할 수 없음";
    else if (list.defaultId->empty()) text += L"\n  기본 장치 없음";
}
}

manager::AudioStatus manager::readAudioStatus(IMMDeviceEnumerator* enumerator, bool machineOnly)
{
    AudioStatus snapshot;
    auto& text = snapshot.registrationAndConfig;
    unsigned omittedDiagnostics = 0;
    const auto note = [&](std::wstring message)
    {
        constexpr size_t DetailLimit = 8;
        if (snapshot.diagnostics.size() < DetailLimit) snapshot.diagnostics.push_back(std::move(message));
        else ++omittedDiagnostics;
    };
    if (enumerator)
    {
        snapshot.outputs = readEndpoints(*enumerator, eRender, note);
        snapshot.inputs = readEndpoints(*enumerator, eCapture, note);
    }
    else note(L"Core Audio 상태를 확인할 수 없음");

    unsigned registrations = 0;
    bool registrationUnknown = false;
    const auto appendRegistration = [&](const wchar_t* name, const GUID& guid)
    {
        const auto id = guidText(guid);
        const auto apo = checkKey(L"AudioEngine\\AudioProcessingObjects\\" + id, machineOnly);
        const auto com = checkKey(L"CLSID\\" + id + L"\\InprocServer32", machineOnly);
        registrations += (apo == Presence::found ? 1U : 0U) + (com == Presence::found ? 1U : 0U);
        registrationUnknown = registrationUnknown || apo == Presence::unknown || com == Presence::unknown;
        text += std::wstring(L"\n") + name + L" APO 키: " + label(apo) + L" / COM 서버 키: " + label(com);
    };
    text += L"\n";
    appendRegistration(L"Pre-mix", EQUALIZERAPO_PRE_MIX_GUID);
    appendRegistration(L"Post-mix", EQUALIZERAPO_POST_MIX_GUID);
    text += L"\nAPO 등록 상태: ";
    if (registrationUnknown) text += L"조회 실패 또는 접근 제한";
    else if (registrations == 0) { snapshot.registration = Registration::absent; text += L"미설치 (등록 키 없음)"; }
    else if (registrations == 4) { snapshot.registration = Registration::present; text += L"등록 키 확인됨"; }
    else { snapshot.registration = Registration::partial; text += L"일부 등록 키만 확인됨"; }
    text += L"\nconfig.txt: " + configStatus(snapshot.config, snapshot.configFile);
    if (!snapshot.configFile.empty()) text += L"\nAPO 설정 파일 경로: " + snapshot.configFile;
    text += L"\n\n실제 음향 처리 상태: 미검증";
    if (omittedDiagnostics)
        snapshot.diagnostics.push_back(L"이 상태 조회에서 추가 오류 " + std::to_wstring(omittedDiagnostics) + L"건 생략");
    return snapshot;
}

std::wstring manager::formatAudioStatus(const AudioStatus& status)
{
    std::wstring text;
    appendEndpoints(text, status.outputs, L"출력");
    text += L"\n\n";
    appendEndpoints(text, status.inputs, L"입력");
    return text + L"\n" + status.registrationAndConfig;
}

std::wstring manager::describeRemoval(IMMDeviceEnumerator* enumerator, const std::wstring& id)
{
    ComPtr<IMMDevice> device;
    const HRESULT result = enumerator->GetDevice(id.c_str(), device.GetAddressOf());
    if (result == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return L"연결 해제 또는 제거";
    DWORD state{};
    if (FAILED(result) || FAILED(device->GetState(&state))) return L"활성 목록 제외 (이유 확인 불가)";
    if (state == DEVICE_STATE_DISABLED) return L"사용 안 함으로 변경";
    if (state == DEVICE_STATE_UNPLUGGED || state == DEVICE_STATE_NOTPRESENT) return L"연결 해제 또는 제거";
    return L"활성 목록 제외 (상태 확인 대기)";
}
