#pragma once

#include <string>
#include <string_view>

namespace manager
{
// Empty properties are unavailable. None of these values confers permission to write.
struct DeviceIdentity
{
    std::wstring guid, stable, container, parent, physical, hardware, interfaceId, unique, serial;
};

// PnP IDs are case-insensitive printable identifiers. Core Audio IDs remain opaque.
inline bool samePnpId(std::wstring_view a, std::wstring_view b)
{
    const auto fold = [](wchar_t c) { return c >= L'a' && c <= L'z' ? c - (L'a' - L'A') : c; };
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (fold(a[i]) != fold(b[i])) return false;
    return true;
}

inline bool pnpPrefix(std::wstring_view value, std::wstring_view prefix)
{
    return samePnpId(value.substr(0, prefix.size()), prefix);
}

inline std::wstring pnpFunction(const std::wstring& id)
{
    const auto last = id.rfind(L'\\');
    if (last == std::wstring::npos || last == id.find(L'\\') || last + 1 == id.size()) return {};
    return id.substr(0, last);
}

inline std::wstring usbCompositeFunction(const std::wstring& function)
{
    if (!pnpPrefix(function, L"USB\\VID_")) return {};
    for (size_t i = 0; i + 6 <= function.size(); ++i)
        if (pnpPrefix(std::wstring_view(function).substr(i), L"&MI_")) return function.substr(0, i);
    return {};
}

enum class IdentityMatch { exact, stableCandidate, hardwareCandidate, conflict, unknown };

inline IdentityMatch matchIdentity(bool sameDirection, bool sameEndpoint,
    const DeviceIdentity& saved, const DeviceIdentity& live)
{
    if (!sameDirection) return IdentityMatch::conflict;
    const auto agrees = [](const auto& a, const auto& b) { return a.empty() || b.empty() || a == b; };
    const auto pnpAgrees = [](const auto& a, const auto& b) { return a.empty() || b.empty() || samePnpId(a, b); };
    if (!agrees(saved.stable, live.stable) || !pnpAgrees(saved.container, live.container) ||
        !pnpAgrees(saved.physical, live.physical) || !pnpAgrees(saved.parent, live.parent) ||
        !pnpAgrees(saved.interfaceId, live.interfaceId) || !pnpAgrees(saved.hardware, live.hardware) ||
        !pnpAgrees(saved.serial, live.serial) || !agrees(saved.unique, live.unique))
        return IdentityMatch::conflict;
    if (sameEndpoint)
    {
        if (saved.guid.empty() || live.guid.empty()) return IdentityMatch::unknown;
        return samePnpId(saved.guid, live.guid) ? IdentityMatch::exact : IdentityMatch::conflict;
    }
    const bool ancestry = (!saved.parent.empty() && samePnpId(saved.parent, live.parent)) ||
        (!saved.physical.empty() && samePnpId(saved.physical, live.physical));
    if (!ancestry) return IdentityMatch::unknown;
    if (!saved.stable.empty() && saved.stable == live.stable) return IdentityMatch::stableCandidate;
    if (!saved.container.empty() && samePnpId(saved.container, live.container)) return IdentityMatch::hardwareCandidate;
    return IdentityMatch::unknown;
}

inline bool rememberIdentity(DeviceIdentity& saved, const DeviceIdentity& live, bool* enriched = nullptr)
{
    if (live.guid.empty() || matchIdentity(true, true, saved, live) == IdentityMatch::conflict) return false;
    for (auto field : {&DeviceIdentity::guid, &DeviceIdentity::stable, &DeviceIdentity::container,
        &DeviceIdentity::parent, &DeviceIdentity::physical, &DeviceIdentity::hardware,
        &DeviceIdentity::interfaceId, &DeviceIdentity::unique, &DeviceIdentity::serial})
        if ((saved.*field).empty() && !(live.*field).empty())
        {
            saved.*field = live.*field;
            if (enriched) *enriched = true;
        }
    return true;
}

// Evaluate all active endpoints before presenting the strongest unique manual candidate.
struct MigrationCandidates
{
    IdentityMatch tier{IdentityMatch::unknown};
    size_t count{};
    bool blocked{};
    std::wstring name;
    void observe(IdentityMatch match, bool conflict, const std::wstring& label)
    {
        if (match != IdentityMatch::stableCandidate && match != IdentityMatch::hardwareCandidate) return;
        if (tier == IdentityMatch::stableCandidate && match != tier) return;
        if (match != tier) { count = 0; blocked = false; tier = match; }
        ++count;
        blocked |= conflict;
        name = label;
    }
};
}
