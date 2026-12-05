#include "SlotObservation.h"
#include "SlotRepair.h"
#include "../helpers/RegistryHelper.h"
#include <objbase.h>
#include <memory>
#include <type_traits>

namespace
{
std::wstring guidText(const GUID& guid)
{
    wchar_t buffer[39]{};
    StringFromGUID2(guid, buffer, ARRAYSIZE(buffer));
    return buffer;
}

manager::Presence presence(LSTATUS result)
{
    if (result == ERROR_SUCCESS) return manager::Presence::found;
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) return manager::Presence::missing;
    return manager::Presence::unknown;
}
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
    if (!key || mask >= (1U << ARRAYSIZE(FxSlots))) return false;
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
    const auto suffix = endpointPath.rfind(L'\\');
    if (suffix == std::wstring::npos) return false;
    const auto path = L"SOFTWARE\\EqualizerAPO\\Child APOs" + endpointPath.substr(suffix);
    wchar_t version[8]{};
    DWORD size = sizeof(version);
    return RegGetValueW(HKEY_LOCAL_MACHINE, path.c_str(), L"Version", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
        nullptr, version, &size) == ERROR_SUCCESS && wcscmp(version, L"2") == 0;
}

std::wstring manager::endpointPath(const std::wstring& guid, bool capture)
{
    return std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\") +
        (capture ? L"Capture\\" : L"Render\\") + guid;
}

manager::Presence manager::observeSlots(const std::wstring& path, unsigned& observed, bool& emptySlots)
{
    observed = 0;
    emptySlots = false;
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
        if (!size || size > sizeof(buffer) || size % sizeof(wchar_t)) { unknown = true; continue; }
        const auto end = buffer + size / sizeof(wchar_t);
        for (const wchar_t* value = buffer; value < end && *value; value += wcsnlen_s(value, end - value) + 1)
        {
            if (wcsnlen_s(value, end - value) == static_cast<size_t>(end - value)) { unknown = true; break; }
            if (_wcsicmp(value, pre.c_str()) && _wcsicmp(value, post.c_str())) continue;
            found = true;
            if (i >= 5 || type != REG_SZ || _wcsicmp(value, apoSlotGuid(i).c_str())) ambiguous = true;
            else mask |= 1U << i;
        }
    }
    emptySlots = allAbsent;
    if (!unknown && !ambiguous) observed = mask;
    return found ? Presence::found : (unknown ? Presence::unknown : Presence::missing);
}
