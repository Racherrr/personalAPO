#include "AudioStatus.h"
#include "SlotRepair.h"
#include "RecoveryIdentity.h"
#include "TargetSettings.h"

#include <objbase.h>
#include <ktmw32.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwchar>
#include <utility>
#include <memory>
#include <type_traits>

namespace
{
using namespace manager;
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

bool missing(HKEY key, unsigned index)
{
    return RegQueryValueExW(key, fxValueName(index).c_str(), nullptr, nullptr, nullptr, nullptr) == ERROR_FILE_NOT_FOUND;
}

bool matches(HKEY key, unsigned index)
{
    const auto guid = apoSlotGuid(index);
    wchar_t value[39]{};
    DWORD size = sizeof(value);
    return RegGetValueW(key, nullptr, fxValueName(index).c_str(), RRF_RT_REG_SZ,
        nullptr, value, &size) == ERROR_SUCCESS && _wcsicmp(guid.c_str(), value) == 0 &&
        size == (guid.size() + 1) * sizeof(wchar_t);
}

bool verifySlots(HKEY key, unsigned mask)
{
    if (!key) return false;
    for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
        if ((mask & (1U << i)) ? !matches(key, i) : !missing(key, i)) return false;
    return true;
}

bool compatible(HKEY key, unsigned mask)
{
    DWORD flags{}, size = sizeof(flags);
    const auto enabled = RegGetValueW(key, nullptr, L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5",
        RRF_RT_REG_DWORD, nullptr, &flags, &size);
    if (enabled != ERROR_FILE_NOT_FOUND && (enabled != ERROR_SUCCESS || flags != 0)) return false;
    for (unsigned i = 2; i <= 4; ++i)
    {
        if (!(mask & (1U << i))) continue;
        const auto name = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b}," + std::to_wstring(FxSlots[i]);
        wchar_t modes[1024]{};
        size = sizeof(modes);
        if (RegGetValueW(key, nullptr, name.c_str(), RRF_RT_REG_MULTI_SZ, nullptr, modes, &size) != ERROR_SUCCESS ||
            !modes[0]) return false;
    }
    return true;
}

bool hasInstallHistory(const std::wstring& endpointPath)
{
    const auto path = L"SOFTWARE\\EqualizerAPO\\Child APOs" + endpointPath.substr(endpointPath.rfind(L'\\'));
    wchar_t version[8]{};
    DWORD size = sizeof(version);
    return RegGetValueW(HKEY_LOCAL_MACHINE, path.c_str(), L"Version", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
        nullptr, version, &size) == ERROR_SUCCESS && wcscmp(version, L"2") == 0;
}

bool eligible(IMMDevice* device, Direction direction)
{
    DWORD state{};
    ComPtr<IMMEndpoint> endpoint;
    EDataFlow flow{};
    return SUCCEEDED(device->GetState(&state)) && state == DEVICE_STATE_ACTIVE &&
        SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(endpoint.GetAddressOf()))) &&
        SUCCEEDED(endpoint->GetDataFlow(&flow)) && flow == (direction == Direction::input ? eCapture : eRender);
}

bool prerequisites()
{
    const auto status = readAudioStatus(nullptr, true);
    return status.registration == Registration::present && status.config == Presence::found;
}

class RegistryRepair
{
public:
    RegistryRepair(std::wstring path, IMMDevice* device, Direction direction)
        : path_(std::move(path)), device_(device), direction_(direction) {}

    bool backup(unsigned mask)
    {
        // Restore only into absent slots. The complete before-image of those values is absence.
        key_ = transaction_.open(path_, KEY_QUERY_VALUE | KEY_SET_VALUE);
        return key_ && compatible(key_.get(), mask) && verifySlots(key_.get(), originalSlots_);
    }
    bool write(unsigned mask)
    {
        if (!eligible(device_, direction_) || !prerequisites()) return false;
        for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
        {
            if (!(mask & (1U << i))) continue;
            const auto guid = apoSlotGuid(i);
            if (RegSetValueExW(key_.get(), fxValueName(i).c_str(), 0, REG_SZ,
                    reinterpret_cast<const BYTE*>(guid.c_str()),
                    static_cast<DWORD>((guid.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) return false;
        }
        return true;
    }
    bool verify(unsigned mask) const { return verifySlots(key_.get(), mask); }
    bool commit() const { return CommitTransaction(transaction_.handle) != FALSE; }
    bool rollback() const { return RollbackTransaction(transaction_.handle) != FALSE; }

    bool verifyCommitted(unsigned mask) const
    {
        HKEY raw{};
        RegOpenKeyExW(HKEY_LOCAL_MACHINE, path_.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw);
        const Key key(raw, RegCloseKey);
        return verifySlots(key.get(), mask) && prerequisites();
    }
    bool restoreCommitted(unsigned mask) const
    {
        Transaction restore;
        const auto key = restore.open(path_, KEY_QUERY_VALUE | KEY_SET_VALUE);
        if (!verifySlots(key.get(), mask)) return false;
        for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
            if ((mask & (1U << i)) && RegDeleteValueW(key.get(), fxValueName(i).c_str()) != ERROR_SUCCESS)
                return false;
        return verifySlots(key.get(), originalSlots_) && CommitTransaction(restore.handle);
    }

private:
    const unsigned originalSlots_ = 0;
    std::wstring path_;
    IMMDevice* device_;
    Direction direction_;
    Transaction transaction_;
    Key key_{nullptr, RegCloseKey};
};

RepairResult run(const wchar_t* directionArg, const wchar_t* id)
{
    const std::wstring directionText(directionArg);
    if (directionText != L"input" && directionText != L"output") return RepairResult::invalidRequest;
    Target requested{directionText == L"input" ? Direction::input : Direction::output, id};
    if (requested.id.empty() || requested.id.size() > EndpointIdLimit) return RepairResult::invalidRequest;

    const HANDLE lock = CreateMutexW(nullptr, FALSE, L"Global\\personalAPO.Recovery.88F444D1-FA5E-4D2B-825F-66FBACCE1069");
    const auto lockError = GetLastError();
    if (!lock) return RepairResult::busy;
    const std::unique_ptr<void, decltype(&CloseHandle)> owned(lock, CloseHandle);
    if (lockError == ERROR_ALREADY_EXISTS) return RepairResult::busy;

    TargetSettings settings;
    std::vector<Target> targets;
    if (!settings.load(targets)) return RepairResult::notSelected;
    const auto selected = std::find(targets.begin(), targets.end(), requested);
    if (selected == targets.end()) return RepairResult::notSelected;
    const auto mask = selected->observedSlots;
    if (!knownMode(mask, requested.direction == Direction::input)) return RepairResult::unclearMode;

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(enumerator.GetAddressOf()))) ||
        FAILED(enumerator->GetDevice(id, device.GetAddressOf())) || !eligible(device.Get(), requested.direction))
        return RepairResult::inactive;

    const auto path = endpointRegistryPath(device.Get(), requested.direction);
    if (path.empty() || !hasInstallHistory(path) || !prerequisites()) return RepairResult::prerequisites;

    std::wstring slots;
    for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
        if (mask & (1U << i)) slots += L" " + std::to_wstring(FxSlots[i]);
    const auto message = L"이 장치의 비어 있는 APO 슬롯을 이전에 확인한 구성으로 복구합니다.\n" +
        directionText + L" " + requested.id + L"\nFX 슬롯 번호:" + slots + L"\n\n계속하시겠습니까?";
    if (MessageBoxW(nullptr, message.c_str(), Caption, MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
        return RepairResult::cancelled;

    TargetSettings currentSettings;
    targets.clear();
    if (!currentSettings.load(targets)) return RepairResult::notSelected;
    const auto current = std::find(targets.begin(), targets.end(), requested);
    if (current == targets.end() || current->observedSlots != mask) return RepairResult::notSelected;
    if (!eligible(device.Get(), requested.direction)) return RepairResult::inactive;
    if (!hasInstallHistory(path) || !prerequisites()) return RepairResult::prerequisites;

    RegistryRepair repair(path + L"\\FxProperties", device.Get(), requested.direction);
    return repairSlots(repair, mask);
}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    int count{};
    const std::unique_ptr<LPWSTR, decltype(&LocalFree)> args(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!args || count != 5 || std::wstring(args.get()[1]) != L"restore-slots")
        return static_cast<int>(RepairResult::invalidRequest);
    const auto sid = recoveryUserSid();
    if (sid.empty() || sid != args.get()[4]) return static_cast<int>(RepairResult::notSelected);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return static_cast<int>(RepairResult::prerequisites);
    const auto result = run(args.get()[2], args.get()[3]);
    CoUninitialize();
    return static_cast<int>(result);
}
