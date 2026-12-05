#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>
#include <type_traits>
#include <utility>

namespace manager
{
// Byte-exact registry values, ordered independently of registry enumeration.
inline std::wstring registryDigest(HKEY raw, const std::vector<std::wstring>& skip = {}, bool includeSecurity = false)
{
    DWORD children{}, count{};
    FILETIME before{}, after{};
    if (RegQueryInfoKeyW(raw, nullptr, nullptr, nullptr, &children, nullptr, nullptr, &count, nullptr, nullptr,
        nullptr, &before) != ERROR_SUCCESS || children || (!includeSecurity && !count) || count > 64) return {};
    std::vector<std::vector<BYTE>> rows;
    for (DWORD n = 0; n < count; ++n)
    {
        wchar_t name[256]{};
        std::array<BYTE, 4096> data{};
        DWORD chars = ARRAYSIZE(name), bytes = static_cast<DWORD>(data.size()), type{};
        if (RegEnumValueW(raw, n, name, &chars, nullptr, &type, data.data(), &bytes) != ERROR_SUCCESS) return {};
        if (std::any_of(skip.begin(), skip.end(), [&](const auto& value) { return _wcsicmp(name, value.c_str()) == 0; }))
            continue;
        std::vector<BYTE> row;
        const auto append = [&](const void* start, size_t size) {
            const auto* ptr = static_cast<const BYTE*>(start);
            row.insert(row.end(), ptr, ptr + size);
        };
        append(&chars, sizeof(chars)); append(name, chars * sizeof(wchar_t));
        append(&type, sizeof(type)); append(&bytes, sizeof(bytes)); append(data.data(), bytes);
        rows.push_back(std::move(row));
    }
    std::sort(rows.begin(), rows.end());
    std::vector<BYTE> input;
    for (const auto& row : rows) input.insert(input.end(), row.begin(), row.end());
    if (includeSecurity)
    {
        alignas(DWORD) std::array<BYTE, 16384> security{};
        DWORD bytes = static_cast<DWORD>(security.size());
        if (RegGetKeySecurity(raw, OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION |
                DACL_SECURITY_INFORMATION, security.data(), &bytes) != ERROR_SUCCESS || bytes > security.size()) return {};
        input.insert(input.end(), security.begin(), security.begin() + bytes);
    }
    if (RegQueryInfoKeyW(raw, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        nullptr, &after) != ERROR_SUCCESS || CompareFileTime(&before, &after)) return {};
    std::array<BYTE, 32> hash{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, input.data(), static_cast<ULONG>(input.size()),
        hash.data(), static_cast<ULONG>(hash.size())) < 0) return {};
    constexpr wchar_t digits[] = L"0123456789abcdef";
    std::wstring digest;
    for (auto b : hash) { digest += digits[b >> 4]; digest += digits[b & 15]; }
    return digest;
}

inline std::wstring historyKeyPath(const std::wstring& guid)
{
    return L"SOFTWARE\\EqualizerAPO\\Child APOs\\" + guid;
}

inline std::wstring historyDigest(const std::wstring& guid)
{
    HKEY raw{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, historyKeyPath(guid).c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &raw)
        != ERROR_SUCCESS) return {};
    const std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> key(raw, RegCloseKey);
    return registryDigest(raw);
}
}
