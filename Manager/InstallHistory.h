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
// Include every value (name, type and raw bytes) of the bounded upstream install history.
inline std::wstring historyDigest(const std::wstring& guid)
{
    HKEY raw{};
    const auto path = L"SOFTWARE\\EqualizerAPO\\Child APOs\\" + guid;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) return {};
    const std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> key(raw, RegCloseKey);
    DWORD children{}, count{};
    FILETIME before{}, after{};
    if (RegQueryInfoKeyW(raw, nullptr, nullptr, nullptr, &children, nullptr, nullptr, &count, nullptr, nullptr,
        nullptr, &before) != ERROR_SUCCESS || children || !count || count > 64) return {};
    std::vector<std::vector<BYTE>> rows;
    for (DWORD n = 0; n < count; ++n)
    {
        wchar_t name[256]{};
        std::array<BYTE, 4096> data{};
        DWORD chars = ARRAYSIZE(name), bytes = static_cast<DWORD>(data.size()), type{};
        if (RegEnumValueW(raw, n, name, &chars, nullptr, &type, data.data(), &bytes) != ERROR_SUCCESS) return {};
        std::vector<BYTE> row;
        const auto append = [&](const void* start, size_t size) {
            const auto* ptr = static_cast<const BYTE*>(start);
            row.insert(row.end(), ptr, ptr + size);
        };
        append(&chars, sizeof(chars)); append(name, chars * sizeof(wchar_t));
        append(&type, sizeof(type)); append(&bytes, sizeof(bytes)); append(data.data(), bytes);
        rows.push_back(std::move(row));
    }
    if (RegQueryInfoKeyW(raw, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        nullptr, &after) != ERROR_SUCCESS || CompareFileTime(&before, &after)) return {};
    std::sort(rows.begin(), rows.end());
    std::vector<BYTE> input;
    for (const auto& row : rows) input.insert(input.end(), row.begin(), row.end());
    std::array<BYTE, 32> hash{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, input.data(), static_cast<ULONG>(input.size()),
        hash.data(), static_cast<ULONG>(hash.size())) < 0) return {};
    constexpr wchar_t digits[] = L"0123456789abcdef";
    std::wstring digest;
    for (auto b : hash) { digest += digits[b >> 4]; digest += digits[b & 15]; }
    return digest;
}
}
