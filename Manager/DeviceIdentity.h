#pragma once

#include <string>

namespace manager
{
// Empty properties are unavailable. None of these values confers permission to write.
struct DeviceIdentity
{
    std::wstring guid, stable, container, parent, physical, hardware, interfaceId, unique, serial;
};

inline void rememberIdentity(DeviceIdentity& saved, const DeviceIdentity& live)
{
    for (auto field : {&DeviceIdentity::guid, &DeviceIdentity::stable, &DeviceIdentity::container,
        &DeviceIdentity::parent, &DeviceIdentity::physical, &DeviceIdentity::hardware,
        &DeviceIdentity::interfaceId, &DeviceIdentity::unique, &DeviceIdentity::serial})
        if (!(live.*field).empty()) saved.*field = live.*field;
}

enum class IdentityMatch { exact, stableCandidate, hardwareCandidate, conflict, unknown };

inline IdentityMatch matchIdentity(bool sameDirection, bool sameEndpoint,
    const DeviceIdentity& saved, const DeviceIdentity& live)
{
    if (!sameDirection) return IdentityMatch::conflict;
    const auto agrees = [](const auto& a, const auto& b) { return a.empty() || b.empty() || a == b; };
    if (!agrees(saved.stable, live.stable) || !agrees(saved.container, live.container) ||
        !agrees(saved.physical, live.physical) || !agrees(saved.parent, live.parent) ||
        !agrees(saved.interfaceId, live.interfaceId) || !agrees(saved.hardware, live.hardware) ||
        !agrees(saved.serial, live.serial) || !agrees(saved.unique, live.unique))
        return IdentityMatch::conflict;
    if (sameEndpoint)
    {
        if (saved.guid.empty() || live.guid.empty()) return IdentityMatch::unknown;
        return saved.guid == live.guid ? IdentityMatch::exact : IdentityMatch::conflict;
    }
    const bool ancestry = (!saved.parent.empty() && saved.parent == live.parent) ||
        (!saved.physical.empty() && saved.physical == live.physical);
    if (!ancestry) return IdentityMatch::unknown;
    if (!saved.stable.empty() && saved.stable == live.stable) return IdentityMatch::stableCandidate;
    if (!saved.container.empty() && saved.container == live.container) return IdentityMatch::hardwareCandidate;
    return IdentityMatch::unknown;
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
