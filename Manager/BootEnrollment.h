#pragma once
#include "RegistryRepair.h"
#include "BootPolicy.h"
#include "BootFx.h"

namespace manager::boot
{
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
using authorization::Receipt;

inline std::wstring pin(const fs::path& dir, const std::wstring& guid, Receipt& record)
{
    std::wstring data;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!authorization::readProtectedText(authorization::receiptPath(dir, guid, false), data, &info) ||
        !authorization::decodeReceipt(data, record) || !knownMode(record.mask, false) ||
        record.history != historyDigest(guid)) return {};
    // Device Selector replaces the file on re-registration. A new receipt needs new consent.
    for (auto part : {info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow,
            info.ftCreationTime.dwHighDateTime, info.ftCreationTime.dwLowDateTime})
        data += L":" + std::to_wstring(part);
    std::array<BYTE, 32> hash{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<BYTE*>(data.data()),
        static_cast<ULONG>(data.size() * sizeof(wchar_t)), hash.data(), static_cast<ULONG>(hash.size())) < 0) return {};
    constexpr wchar_t hex[] = L"0123456789abcdef";
    std::wstring result;
    for (auto b : hash) { result += hex[b >> 4]; result += hex[b & 15]; }
    return result;
}

inline const Endpoint* uniqueOutput(const AudioStatus& snapshot, const std::wstring& guid)
{
    if (!snapshot.outputs.complete || snapshot.registration != Registration::present ||
        snapshot.config != Presence::found) return nullptr;
    const Endpoint* result{};
    for (const auto& output : snapshot.outputs.active)
    {
        if (output.guid.empty()) return nullptr;
        if (!samePnpId(output.guid, guid)) continue;
        if (result) return nullptr;
        result = &output;
    }
    return result;
}

inline std::wstring fxDigest(const std::wstring& guid, unsigned mask)
{
    HKEY raw{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (endpointPath(guid, false) + L"\\FxProperties").c_str(),
        0, KEY_READ | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) return {};
    repair::Key key(raw, RegCloseKey);
    if (!layout(raw, mask) || !compatible(raw, mask)) return {};
    return FxTree{}.hash(raw, mask);
}

inline bool vacant(const Grant& grant, unsigned expected)
{
    const auto path = endpointPath(grant.guid, false);
    HKEY raw{};
    if (!hasInstallHistory(path) || RegOpenKeyExW(HKEY_LOCAL_MACHINE, (path + L"\\FxProperties").c_str(),
        0, KEY_READ | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) return false;
    repair::Key key(raw, RegCloseKey);
    return layout(raw, 0) && compatible(raw, expected) && FxTree{}.hash(raw, 0) == grant.fx;
}

inline std::wstring enroll(const fs::path& dir, std::wstring& description, int& error)
{
    TargetSettings settings;
    std::vector<Target> targets;
    ComPtr<IMMDeviceEnumerator> enumerator;
    error = noTargets;
    if (!settings.load(targets, false) || targets.empty()) return {};
    error = busyState;
    if (migrationPending() || !authorization::recoveryUnblocked(dir)) return {};
    error = runtimeMissing;
    if (!repair::installedRuntime(dir)) return {};
    error = unavailable;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(enumerator.GetAddressOf())))) return {};
    const auto snapshot = readAudioStatus(enumerator.Get(), true);
    if (!snapshot.outputs.complete || snapshot.outputs.active.empty()) return {};
    if (snapshot.registration != Registration::present || snapshot.config != Presence::found)
    { error = runtimeMissing; return {}; }
    error = noTargets;
    std::wstring text;
    for (const auto& target : targets)
    {
        if (!selectable(target)) continue;
        error = (std::max)(error, int(mismatch));
        const auto& guid = target.identity.guid;
        auto* output = uniqueOutput(snapshot, guid);
        if (!output || output->id != target.id || output->apoBinding != Presence::found ||
            output->observedSlots != target.observedSlots) continue;
        ComPtr<IMMDevice> device;
        Receipt record;
        error = (std::max)(error, int(invalidReceipt));
        const auto fingerprint = pin(dir, guid, record);
        if (fingerprint.empty() || FAILED(enumerator->GetDevice(target.id.c_str(), device.GetAddressOf())) ||
            !authorization::bound(record, target.observedSlots, target.id, guid, readIdentity(device.Get())) ||
            record.attempts || !hasInstallHistory(endpointPath(guid, false))) continue;
        const Grant grant{guid, fingerprint, fxDigest(guid, record.mask)};
        if (grant.fx.empty()) { error = conflictingFx; continue; }
        text += grant.line();
        auto name = output->name.substr(0, 80);
        std::replace_if(name.begin(), name.end(), [](auto ch) { return ch < L' '; }, L' ');
        description += L"\n• " + name + L"  " + guid;
    }
    std::vector<Grant> grants;
    if (text.empty()) return {};
    if (!parse(text, grants)) { error = invalidPolicy; return {}; }
    error = 0;
    return text;
}

}
