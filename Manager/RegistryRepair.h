#pragma once
#include "AudioStatus.h"
#include "IdentityProperties.h"
#include "DevLifecycleLock.h"
#include "../DeviceSelector/NativeAudioRestart.h"
#include "SlotRepair.h"
#include "RecoveryAuthorization.h"
#include "TargetSettings.h"
#include "Reconstruction.h"
#include "MigrationJournal.h"

#include <objbase.h>
#include <ktmw32.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwchar>
#include <functional>
#include <utility>
#include <memory>
#include <type_traits>

namespace manager::repair
{
using Microsoft::WRL::ComPtr;
using Key = std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)>;
constexpr wchar_t Caption[] = L"personalAPO 수동 복구";

struct Transaction
{
    HANDLE handle = CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr);
    ~Transaction() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    Key open(const std::wstring& path, REGSAM access) const
    {
        HKEY key{};
        if (handle != INVALID_HANDLE_VALUE)
            RegOpenKeyTransactedW(HKEY_LOCAL_MACHINE, path.c_str(), 0,
                access | KEY_WOW64_64KEY, &key, handle, nullptr);
        return Key(key, RegCloseKey);
    }
};

inline bool prerequisites()
{
    const auto status = readAudioStatus(nullptr, true);
    return status.registration == Registration::present && status.config == Presence::found;
}

inline bool installedRuntime(const std::filesystem::path& directory)
{
    DWORD owner{}, ownerSize = sizeof(owner);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", L"PersonalApoDev",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &owner, &ownerSize) != ERROR_SUCCESS || owner != 1)
        return false;
    for (const auto* key : {L"InstallPath", L"ConfigPath"})
    {
        wchar_t value[32768]{};
        DWORD bytes = sizeof(value);
        const auto expected = std::wstring(key) == L"InstallPath" ? directory : directory.parent_path() / L"config";
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", key, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
            nullptr, value, &bytes) != ERROR_SUCCESS || _wcsicmp(value, expected.c_str())) return false;
    }
    for (const auto* name : {L"EqualizerAPO.dll", L"fftw3f.dll", L"sndfile.dll"})
        if (!authorization::protectedObject(directory / name)) return false;
    for (unsigned index : {0U, 1U})
    {
        wchar_t dll[32768]{};
        DWORD size = sizeof(dll);
        const auto com = L"SOFTWARE\\Classes\\CLSID\\" + apoSlotGuid(index) + L"\\InprocServer32";
        if (RegGetValueW(HKEY_LOCAL_MACHINE, com.c_str(), nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
            nullptr, dll, &size) != ERROR_SUCCESS || _wcsicmp(dll, (directory / L"EqualizerAPO.dll").c_str()))
            return false;
    }
    return true;
}

class RegistryRepair
{
public:
    RegistryRepair(std::wstring path, IMMDevice* device, Direction direction, std::function<bool()> permitted,
        const ReconstructionPlan& plan)
        : path_(std::move(path)), device_(device), direction_(direction), permitted_(std::move(permitted)), plan_(plan) {}

    bool backup(unsigned)
    {
        // Restore only into absent slots. The complete before-image of those values is absence.
        key_ = transaction_.open(path_, fxAccess() | KEY_SET_VALUE);
        history_ = transaction_.open(historyKeyPath(plan_.guid), KEY_READ);
        return plan_.matches(key_.get(), history_.get(), plan_.present);
    }
    bool write(unsigned mask)
    {
        if (!eligible(device_, direction_) || !prerequisites() || !permitted_()) return false;
        if (!plan_.matches(key_.get(), history_.get(), plan_.present)) return false;
        for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
        {
            if (!((mask & ~plan_.present) & (1U << i))) continue;
            const auto guid = apoSlotGuid(i);
            if (RegSetValueExW(key_.get(), fxValueName(i).c_str(), 0, REG_SZ,
                    reinterpret_cast<const BYTE*>(guid.c_str()),
                    static_cast<DWORD>((guid.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) return false;
        }
        return true;
    }
    bool verify(unsigned mask) const { return plan_.matches(key_.get(), history_.get(), mask); }
    bool commit() const
    {
        // Compare the staged post-image and the associated history immediately before commit.
        return verify(plan_.expected) && CommitTransaction(transaction_.handle) != FALSE;
    }
    bool rollback() const { return RollbackTransaction(transaction_.handle) != FALSE; }

    bool verifyBefore() const { return verifyLive(plan_.present); }
    bool verifyCommitted(unsigned mask) const { return verifyLive(mask) && prerequisites(); }

    bool restoreCommitted(unsigned mask) const
    {
        Transaction restore;
        const auto key = restore.open(path_, fxAccess() | KEY_SET_VALUE);
        const auto history = restore.open(historyKeyPath(plan_.guid), KEY_READ);
        if (!plan_.matches(key.get(), history.get(), mask)) return false;
        for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
            if (((mask & ~plan_.present) & (1U << i)) &&
                RegDeleteValueW(key.get(), fxValueName(i).c_str()) != ERROR_SUCCESS) return false;
        return plan_.matches(key.get(), history.get(), plan_.present) && CommitTransaction(restore.handle);
    }

private:
    REGSAM fxAccess() const
    {
        return KEY_QUERY_VALUE | READ_CONTROL | (plan_.pinnedBoot ? KEY_ENUMERATE_SUB_KEYS : 0);
    }

    bool verifyLive(unsigned mask) const
    {
        const auto open = [](const std::wstring& path, REGSAM access) {
            HKEY raw{};
            RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, access | KEY_WOW64_64KEY, &raw);
            return Key(raw, RegCloseKey);
        };
        const auto key = open(path_, fxAccess());
        const auto history = open(historyKeyPath(plan_.guid), KEY_READ);
        return plan_.matches(key.get(), history.get(), mask);
    }

    std::wstring path_;
    IMMDevice* device_;
    Direction direction_;
    std::function<bool()> permitted_;
    const ReconstructionPlan& plan_;
    Transaction transaction_;
    Key key_{nullptr, RegCloseKey};
    Key history_{nullptr, RegCloseKey};
};

}
