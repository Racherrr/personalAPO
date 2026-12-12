#pragma once
#include "InstallHistory.h"
#include "SlotObservation.h"
#include "SlotRepair.h"
#include <objbase.h>

namespace manager::boot
{
// A grant pins the full OEM tree. Only the exact root values owned by the
// approved APO are omitted, so the same fingerprint proves absence and restoration.
class FxTree
{
    std::vector<BYTE> bytes_;
    unsigned nodes_{};
    unsigned values_{};

    bool put(const void* address, DWORD size)
    {
        if (bytes_.size() + sizeof(size) + size > 4 * 1024 * 1024) return false;
        const auto length = reinterpret_cast<const BYTE*>(&size);
        bytes_.insert(bytes_.end(), length, length + sizeof(size));
        const auto data = static_cast<const BYTE*>(address);
        if (size) bytes_.insert(bytes_.end(), data, data + size);
        return true;
    }
    bool name(const std::wstring& value)
    {
        return put(value.data(), static_cast<DWORD>(value.size() * sizeof(wchar_t)));
    }
    bool visit(HKEY key, unsigned omit, unsigned depth)
    {
        FILETIME before{}, after{};
        DWORD children{}, count{}, maxValue{};
        if (!key || depth > 8 || ++nodes_ > 128 ||
            RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &children, nullptr, nullptr, &count, nullptr,
                &maxValue, nullptr, &before) != ERROR_SUCCESS ||
            children > 127 || count > 1024 || (values_ += count) > 4096 || maxValue > 65536) return false;
        alignas(DWORD) std::array<BYTE, 16384> security{};
        DWORD size = static_cast<DWORD>(security.size());
        if (RegGetKeySecurity(key, OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION |
            DACL_SECURITY_INFORMATION, security.data(), &size) != ERROR_SUCCESS || !put(security.data(), size)) return false;

        std::vector<std::wstring> names;
        for (DWORD i = 0; i < count; ++i)
        {
            wchar_t buffer[512]{};
            DWORD chars = ARRAYSIZE(buffer);
            if (RegEnumValueW(key, i, buffer, &chars, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS ||
                wcslen(buffer) != chars) return false;
            bool owned = false;
            for (unsigned slot = 0; omit && slot < ARRAYSIZE(FxSlots); ++slot)
                if ((omit & (1U << slot)) && !_wcsicmp(buffer, fxValueName(slot).c_str())) owned = true;
            if (!owned) names.emplace_back(buffer);
        }
        std::sort(names.begin(), names.end());
        const DWORD kept = static_cast<DWORD>(names.size());
        if (!put(&kept, sizeof(kept))) return false;
        std::vector<BYTE> data(maxValue + 1);
        for (const auto& value : names)
        {
            DWORD type{};
            size = maxValue;
            if (RegQueryValueExW(key, value.c_str(), nullptr, &type, data.data(), &size) != ERROR_SUCCESS ||
                type == REG_LINK || !name(value) || !put(&type, sizeof(type)) || !put(data.data(), size)) return false;
        }
        if (!put(&children, sizeof(children))) return false;
        names.clear();
        for (DWORD i = 0; i < children; ++i)
        {
            wchar_t buffer[256]{};
            DWORD chars = ARRAYSIZE(buffer);
            if (RegEnumKeyExW(key, i, buffer, &chars, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS ||
                !chars || wcslen(buffer) != chars || wcschr(buffer, L'\\')) return false;
            names.emplace_back(buffer);
        }
        std::sort(names.begin(), names.end());
        for (const auto& child : names)
        {
            HKEY raw{};
            if (!name(child) || RegOpenKeyExW(key, child.c_str(), REG_OPTION_OPEN_LINK,
                KEY_READ | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) return false;
            std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> handle(raw, RegCloseKey);
            if (!visit(raw, 0, depth + 1)) return false;
        }
        return RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
            nullptr, nullptr, &after) == ERROR_SUCCESS && !CompareFileTime(&before, &after);
    }
public:
    std::wstring hash(HKEY key, unsigned omit)
    {
        if (!visit(key, omit, 0)) return {};
        std::array<BYTE, 32> hash{};
        if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, bytes_.data(), static_cast<ULONG>(bytes_.size()),
                hash.data(), static_cast<ULONG>(hash.size())) < 0) return {};
        constexpr wchar_t hex[] = L"0123456789abcdef";
        std::wstring result;
        for (auto b : hash) { result += hex[b >> 4]; result += hex[b & 15]; }
        return result;
    }
};

// Composite effect lists are immutable evidence, never destinations for a write.
inline bool compositeList(const wchar_t* data, size_t chars)
{
    if (chars < 40 || data[chars - 1] != 0) return false;
    size_t pos = 0;
    while (pos < chars - 1)
    {
        GUID guid{};
        if (wcsnlen_s(data + pos, chars - pos) != 38 || data[pos] != L'{' ||
            FAILED(IIDFromString(data + pos, &guid)) || IsEqualGUID(guid, GUID_NULL) ||
            !_wcsicmp(data + pos, apoSlotGuid(0).c_str()) || !_wcsicmp(data + pos, apoSlotGuid(1).c_str()))
            return false;
        pos += 39;
    }
    return pos == chars - 1;
}

inline bool layout(HKEY key, unsigned mask)
{
    if (!key || (mask && !knownMode(mask, false))) return false;
    for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
    {
        wchar_t data[2048]{};
        DWORD type{}, bytes = sizeof(data);
        const auto status = RegQueryValueExW(key, fxValueName(i).c_str(), nullptr, &type,
            reinterpret_cast<BYTE*>(data), &bytes);
        if (mask & (1U << i))
        {
            if (status != ERROR_SUCCESS || type != REG_SZ || bytes != 39 * sizeof(wchar_t) ||
                data[38] || _wcsicmp(data, apoSlotGuid(i).c_str())) return false;
        }
        else if (status != ERROR_FILE_NOT_FOUND &&
            (status != ERROR_SUCCESS || FxSlots[i] < 13 || type != REG_MULTI_SZ || bytes % sizeof(wchar_t) ||
                !compositeList(data, bytes / sizeof(wchar_t)))) return false;
    }
    return true;
}
}
