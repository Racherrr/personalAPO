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


// Keep the opaque endpoint ID in one CommandLineToArgvW argument.
inline std::wstring quoteRecoveryArgument(const std::wstring& arg)
{
    std::wstring result(1, L'"');
    std::size_t slashes = 0;
    for (const auto c : arg)
    {
        if (c == L'\\') { ++slashes; continue; }
        result.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        result += c;
        slashes = 0;
    }
    result.append(2 * slashes, L'\\');
    result += L'"';
    return result;
}
