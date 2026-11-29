#pragma once

#include <windows.h>
#include <sddl.h>
#include <memory>
#include <string>

inline std::wstring recoveryUserSid()
{
    HANDLE raw{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return {};
    const std::unique_ptr<void, decltype(&CloseHandle)> token(raw, CloseHandle);
    alignas(TOKEN_USER) BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    DWORD size{};
    if (!GetTokenInformation(raw, TokenUser, buffer, sizeof(buffer), &size)) return {};
    LPWSTR sid{};
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(buffer)->User.Sid, &sid)) return {};
    const std::unique_ptr<wchar_t, decltype(&LocalFree)> owned(sid, LocalFree);
    return sid;
}
