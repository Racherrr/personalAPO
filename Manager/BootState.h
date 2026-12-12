#pragma once
#include "BootPolicy.h"
#include "RecoveryAuthorization.h"

namespace manager::boot
{
inline bool covers(const std::wstring& guid)
{
    const auto bin = authorization::bin();
    if (bin.empty()) return false;
    std::wstring text;
    if (!authorization::readProtectedText(bin / Policy, text)) return false;
    std::vector<Grant> grants;
    if (!parse(text, grants)) return true;
    for (const auto& grant : grants) if (samePnpId(grant.guid, guid)) return true;
    return false;
}

// Read-only status. Never grant a repair based on the UI's settings or this flag.
inline bool configured()
{
    HKEY service{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\PersonalApoBootRecovery",
            0, KEY_QUERY_VALUE, &service) == ERROR_SUCCESS)
    {
        RegCloseKey(service);
        return true;
    }
    // Recover an interrupted enrollment without scanning the installation on each device event.
    wchar_t root[MAX_PATH]{};
    DWORD bytes = sizeof(root);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion", L"ProgramFilesDir",
            RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, root, &bytes) != ERROR_SUCCESS) return false;
    const auto file = std::filesystem::path(root) / L"personalAPO-Dev" / L"bin" / Policy;
    return GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES && authorization::protectedObject(file);
}
}
