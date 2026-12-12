#include "RegistryRepair.h"
#include "BootRecovery.h"
#include "BootState.h"

namespace
{
using namespace manager;
using namespace manager::repair;
RepairResult run(const wchar_t* directionArg, const wchar_t* id, bool approvalMode, const std::wstring& reconstructionToken)
{
    const auto expired = [approvalMode] {
        return approvalMode && (GetTickCount64() >= boot::WindowMs || boot::configured());
    };
    if (expired()) return RepairResult::cancelled;
    const bool reconstruct = !reconstructionToken.empty();
    const std::wstring directionText(directionArg);
    if (directionText != L"input" && directionText != L"output") return RepairResult::invalidRequest;
    Target requested{directionText == L"input" ? Direction::input : Direction::output, id};
    if (requested.id.empty() || requested.id.size() > EndpointIdLimit) return RepairResult::invalidRequest;

    DevLifecycleLock operation;
    if (!operation || migrationPending()) return RepairResult::busy;

    TargetSettings settings;
    std::vector<Target> targets;
    if (!settings.load(targets, false)) return RepairResult::notSelected;
    const auto selected = std::find(targets.begin(), targets.end(), requested);
    if (selected == targets.end()) return RepairResult::notSelected;
    if (!selected->selected())
        return RepairResult::notSelected;
    if ((approvalMode && !settings.autoEnabled()) || selected->intent != RegistrationIntent::registered ||
        selected->identity.guid.empty()) return RepairResult::notSelected;
    const auto logicalId = selected->logicalId;
    const auto identity = selected->identity;
    const auto mask = selected->observedSlots;
    if (!knownMode(mask, requested.direction == Direction::input)) return RepairResult::unclearMode;

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(enumerator.GetAddressOf()))) ||
        FAILED(enumerator->GetDevice(id, device.GetAddressOf())) || !eligible(device.Get(), requested.direction) ||
        !sameEndpointId(device.Get(), requested.id))
        return RepairResult::inactive;

    if (!identity.guid.empty() && matchIdentity(true, true, identity, readIdentity(device.Get())) != IdentityMatch::exact)
        return RepairResult::inactive;
    const auto path = endpointRegistryPath(device.Get(), requested.direction);
    if (path.empty() || !hasInstallHistory(path) || !prerequisites()) return RepairResult::prerequisites;

    const auto directory = authorization::bin();
    wchar_t executable[32768]{};
    const auto length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
    if (directory.empty() || !length || length >= ARRAYSIZE(executable) ||
        _wcsicmp((directory / L"PersonalApoRecovery.exe").c_str(), executable) ||
        !authorization::protectedObject(executable))
        return RepairResult::prerequisites;
    if (!installedRuntime(directory)) return RepairResult::prerequisites;
    const auto receiptPath = authorization::receiptPath(directory, identity.guid, requested.direction == Direction::input);
    authorization::Receipt receipt;
    const auto authorized = [&] {
        return authorization::load(receiptPath, receipt) && authorization::available(receipt) &&
            authorization::bound(receipt, mask, requested.id, identity.guid, readIdentity(device.Get()));
    };
    if (!authorized()) return RepairResult::prerequisites;
    if (!authorization::recoveryUnblocked(directory)) return RepairResult::rollbackFailed;
    std::optional<ReconstructionPlan> plan;
    if (reconstruct)
    {
        std::wstring reason;
        plan = planReconstruction(enumerator.Get(), *selected, receipt, reason);
        if (!plan || plan->token() != reconstructionToken) return RepairResult::planChanged;
    }
    else
    {
        if (previewSlotRepair(enumerator.Get(), *selected)) return RepairResult::conflictingSlot;
        plan = planSlotRepair(*selected, receipt);
        if (!plan) return RepairResult::conflictingSlot;
    }

    std::wstring slots;
    for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
        if (plan->addition() & (1U << i)) slots += L" " + std::to_wstring(FxSlots[i]);
    auto name = endpointName(device.Get());
    if (name.size() > 160) name.resize(160);
    std::replace_if(name.begin(), name.end(), [](wchar_t c) { return c < L' '; }, L' ');
    const auto message = reconstruct ? plan->summary + L"\n\n등록을 재구성할까요?" : L"장치: " + (name.empty() ? L"(이름 확인 불가)" : name) +
        (requested.direction == Direction::input ? L" (입력)\n" : L" (출력)\n") +
        L"Endpoint ID: " + requested.id + L"\n복구할 빈 APO 슬롯:" + slots + L"\n슬롯 복구 후 오디오 서비스를 다시 시작합니다. 재생·녹음·통화가 잠시 중단됩니다. 계속하시겠습니까?";
    if (MessageBoxW(nullptr, message.c_str(), Caption, MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
        return RepairResult::cancelled;

    if (expired()) return RepairResult::cancelled;
    TargetSettings currentSettings;
    targets.clear();
    if (!currentSettings.load(targets, false)) return RepairResult::notSelected;
    const auto current = std::find(targets.begin(), targets.end(), requested);
    if (current == targets.end() || current->observedSlots != mask ||
        !current->selected()) return RepairResult::notSelected;
    if (!eligible(device.Get(), requested.direction)) return RepairResult::inactive;
    if (!hasInstallHistory(path) || !prerequisites() || !installedRuntime(directory)) return RepairResult::prerequisites;

    if (current->logicalId != logicalId || current->intent != RegistrationIntent::registered ||
        (approvalMode && !currentSettings.autoEnabled()) || !authorized()) return RepairResult::notSelected;
    if (!authorization::recoveryUnblocked(directory)) return RepairResult::rollbackFailed;
    if (matchIdentity(true, true, identity, current->identity) != IdentityMatch::exact)
        return RepairResult::planChanged;
    std::wstring reason;
    const auto latest = reconstruct ? planReconstruction(enumerator.Get(), *current, receipt, reason) :
        planSlotRepair(*current, receipt);
    if (!latest || latest->token() != plan->token()) return RepairResult::planChanged;
    const auto previousReceipt = receipt;
    // Crash, rollback failure, or an interrupted service restart leaves the incident blocked.
    receipt.attempts = 2;
    receipt.last = authorization::utcSeconds();
    const auto interlock = directory / L"repair.blocked";
    if (!authorization::save(interlock, receipt)) return RepairResult::prerequisites;
    if (!authorization::save(receiptPath, receipt))
        return DeleteFileW(interlock.c_str()) ? RepairResult::prerequisites : RepairResult::rollbackFailed;
    const auto stillPermitted = [&] {
        TargetSettings preferences;
        std::vector<Target> records;
        if (expired() || !preferences.load(records, false) || !eligible(device.Get(), requested.direction) ||
            endpointRegistryPath(device.Get(), requested.direction) != path || !hasInstallHistory(path) ||
            !installedRuntime(directory)) return false;
        const auto it = std::find(records.begin(), records.end(), requested);
        if (it == records.end() || !it->selected() || it->observedSlots != mask) return false;
        const auto live = readIdentity(device.Get());
        if (!identity.guid.empty() && matchIdentity(true, true, identity, live) != IdentityMatch::exact) return false;
        return (!approvalMode || preferences.autoEnabled()) && it->logicalId == logicalId &&
            it->intent == RegistrationIntent::registered &&
            authorization::bound(receipt, mask, requested.id, identity.guid, live);
    };
    RegistryRepair repair(path + L"\\FxProperties", device.Get(), requested.direction, stillPermitted, *plan);
    const auto result = repairSlots(repair, mask);
    if (result != RepairResult::success)
    {
        if (result == RepairResult::rolledBack || result == RepairResult::conflictingSlot)
        {
            if (result == RepairResult::rolledBack) receipt.attempts = previousReceipt.attempts + 1;
            else receipt = previousReceipt;
            if (!authorization::save(receiptPath, receipt)) return RepairResult::rollbackFailed;
        }
        if (result != RepairResult::rollbackFailed && !DeleteFileW(interlock.c_str())) return RepairResult::rollbackFailed;
        return result;
    }
    const auto restart = activation::restartRegisteredAudio();
    if (!restart.error.empty() || !restart.unrestored.empty()) return RepairResult::restartFailed;
    ComPtr<IMMDevice> restarted;
    if (!installedRuntime(directory) || !repair.verifyCommitted(mask) || FAILED(enumerator->GetDevice(id, restarted.GetAddressOf())) ||
        !eligible(restarted.Get(), requested.direction) || !sameEndpointId(restarted.Get(), requested.id) ||
        !authorization::bound(receipt, mask, requested.id, identity.guid, readIdentity(restarted.Get())))
        return RepairResult::postRestartUnknown;
    receipt.attempts = 0;
    if (!authorization::save(receiptPath, receipt)) return RepairResult::prerequisites;
    return DeleteFileW(interlock.c_str()) ? RepairResult::success : RepairResult::rollbackFailed;
}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    int count{};
    const std::unique_ptr<LPWSTR, decltype(&LocalFree)> args(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32) || !args || count < 2)
        return static_cast<int>(RepairResult::invalidRequest);
    if (count == 2 && std::wstring(args.get()[1]) == L"--boot-service")
        return boot::dispatch();
    if (count == 4 && (std::wstring(args.get()[1]) == L"--boot-enable" || std::wstring(args.get()[1]) == L"--boot-disable"))
        return boot::configure(std::wstring(args.get()[1]) == L"--boot-enable", args.get()[2], args.get()[3]);
    if (count < 6 || count > 7)
        return static_cast<int>(RepairResult::invalidRequest);
    const std::wstring command(args.get()[1]);
    const bool reconstruct = command == L"reconstruct-r2";
    if (reconstruct ? count != 7 || std::wstring(args.get()[2]) != L"output" :
        count != 6 || (command != L"restore-slots" && command != L"approve-r1"))
        return static_cast<int>(RepairResult::invalidRequest);
    const std::wstring token = reconstruct ? args.get()[6] : L"";
    if (reconstruct && (token.size() < 132 || token.size() > 134 ||
        token.find_first_not_of(L"0123456789abcdef-") != std::wstring::npos))
        return static_cast<int>(RepairResult::invalidRequest);
    const auto sid = recoveryUserSid();
    DWORD session{};
    if (sid.empty() || sid != args.get()[4] || !ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
        !session || std::to_wstring(session) != args.get()[5]) return static_cast<int>(RepairResult::notSelected);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return static_cast<int>(RepairResult::prerequisites);
    const auto result = run(args.get()[2], args.get()[3], command == L"approve-r1", token);
    CoUninitialize();
    return static_cast<int>(result);
}
