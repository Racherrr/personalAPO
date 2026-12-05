#include "ManagerProcess.h"
#include "RecoveryIdentity.h"
#include "SlotRepair.h"
#include <shellapi.h>
#include <algorithm>
#include <filesystem>
#include <iterator>
#include <utility>

namespace manager
{
namespace
{
const wchar_t* directionLabel(manager::Direction direction)
{
    return direction == manager::Direction::input ? L"입력" : L"출력";
}

const manager::EndpointList& devicesFor(const manager::AudioStatus& status, manager::Direction direction)
{
    return direction == manager::Direction::input ? status.inputs : status.outputs;
}

std::wstring describeDecision(manager::Decision decision)
{
    using namespace manager;
    switch (decision.state)
    {
    case DryRunState::excluded: return L"적용 대상 아님";
    case DryRunState::disconnected: return L"활성 연결 없음";
    case DryRunState::notInstalled: return L"APO 전역 미설치";
    case DryRunState::registrationPartial: return L"APO 전역 등록 불완전";
    case DryRunState::unreadable: return L"조회 실패 또는 확인 불가";
    case DryRunState::registered: return L"등록·장치 연결·설정 파일 존재 확인";
    case DryRunState::recheck:
    case DryRunState::candidate:
        break;
    }
    std::wstring text = decision.state == DryRunState::candidate ? L"복구 필요 후보" : L"이상 감지 · 재확인 대기";
    if (decision.faults & SlotMissing) text += L" / 장치 APO 슬롯 연결 없음";
    if (decision.faults & ConfigMissing) text += L" / 설정 파일 없음";
    return text;
}
}

std::vector<manager::Target> Manager::appendTargetMenu(HMENU menu) const
{
    using namespace manager;
    std::vector<Target> choices;
    if (recoveryProcess_)
    {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"APO 적용 대상 (복구 진행 중)");
        return choices;
    }
    if (!settings_.loaded())
    {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"APO 적용 대상 (설정 읽기 실패)");
        return choices;
    }
    const HMENU submenu = CreatePopupMenu();
    if (!submenu) return choices;
    auto add = [&](const Target& target, const std::wstring& name)
    {
        const auto id = target.id.size() > 38 ? target.id.substr(target.id.size() - 38) : target.id;
        const auto caption = std::wstring(directionLabel(target.direction)) + L" " + name + L" [" + id + L"]";
        std::wstring escaped;
        for (wchar_t ch : caption)
        {
            if (ch == L'&') escaped += L'&';
            escaped += ch == L'\t' || ch == L'\n' || ch == L'\r' ? L' ' : ch;
        }
        const bool selected = std::find(targets_.begin(), targets_.end(), target) != targets_.end();
        if (AppendMenuW(submenu, MF_STRING | (selected ? MF_CHECKED : MF_UNCHECKED),
                FirstTargetCommand + choices.size(), escaped.c_str()))
            choices.push_back(target);
    };
    for (const auto direction : {Direction::output, Direction::input})
        for (const auto& device : devicesFor(latest_, direction).active)
            add({direction, device.id,
                latest_.registration == Registration::present ? device.observedSlots : 0}, device.name.empty() ? L"이름 미확인" : device.name);
    for (const auto& target : targets_)
        if (std::find(choices.begin(), choices.end(), target) == choices.end())
            add(target, L"활성 목록에 없음");
    if (choices.empty()) AppendMenuW(submenu, MF_STRING | MF_GRAYED, 0, L"선택할 장치 없음");
    if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), L"APO 적용 대상 (Dry-run)"))
    {
        DestroyMenu(submenu);
        choices.clear();
    }
    return choices;
}

void Manager::toggleTarget(const manager::Target& target)
{
    if (recoveryProcess_) return;
    auto next = targets_;
    const auto existing = std::find(next.begin(), next.end(), target);
    const bool enabling = existing == next.end();
    if (enabling) next.push_back(target);
    else next.erase(existing);
    if (next.size() > manager::TargetLimit || !settings_.save(next, autoEnabled_))
    {
        log(L"적용 대상 저장 실패 또는 대상 수 제한 초과");
        MessageBoxW(window_, L"적용 대상을 저장하지 못했습니다. 최근 이벤트와 설정 파일을 확인하십시오.",
            AppName, MB_OK | MB_ICONWARNING);
        return;
    }
    targets_ = std::move(next);
    refreshStatus(enabling ? L"APO 적용 의도 저장" : L"APO 적용 의도 해제");
}

void Manager::showRecoveryMenu(POINT point)
{
    using namespace manager;
    if (recoveryProcess_) return;
    std::vector<Target> candidates;
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    for (const auto& entry : assessments_)
    {
        if (!entry.shown || entry.shown->state != DryRunState::candidate) continue;
        const auto& records = devicesFor(latest_, entry.target.direction).active;
        const auto endpoint = std::find_if(records.begin(), records.end(), [&](const auto& device) {
            return device.id == entry.target.id;
        });
        const auto caption = std::wstring(directionLabel(entry.target.direction)) + L" " +
            (endpoint == records.end() || endpoint->name.empty() ? entry.target.id : endpoint->name) +
            L" · " + describeDecision(*entry.shown);
        if (AppendMenuW(menu, MF_STRING, FirstRecoveryCommand + candidates.size(), caption.c_str()))
            candidates.push_back(entry.target);
    }
    if (candidates.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"확인된 복구 후보 없음");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const auto choices = appendTargetMenu(menu);
    SetForegroundWindow(window_);
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
        point.x, point.y, 0, window_, nullptr);
    DestroyMenu(menu);
    if (!window_) return;
    PostMessageW(window_, WM_NULL, 0, 0);
    if (command >= FirstRecoveryCommand && command - FirstRecoveryCommand < candidates.size())
        startRepair(candidates[command - FirstRecoveryCommand]);
    else if (command >= FirstTargetCommand && command - FirstTargetCommand < choices.size())
        toggleTarget(choices[command - FirstTargetCommand]);
}

void Manager::repairMessage(const wchar_t* message)
{
    log(message);
    publishStatus();
    MessageBoxW(window_, message, AppName, MB_OK | MB_ICONINFORMATION);
}

void Manager::startRepair(const manager::Target& target)
{
    using namespace manager;
    if (recoveryProcess_) return;
    const auto assessment = std::find_if(assessments_.begin(), assessments_.end(), [&](const auto& entry) {
        return entry.target == target;
    });
    if (assessment == assessments_.end() || !assessment->shown ||
        assessment->shown->state != DryRunState::candidate || assessment->shown->faults != SlotMissing)
    {
        repairMessage(L"슬롯만 누락된 복구 후보가 아닙니다. 설정 파일과 최근 상태를 확인하십시오.");
        return;
    }
    if (!knownMode(target.observedSlots, target.direction == Direction::input))
    {
        repairMessage(L"이전에 확인한 설치 모드가 없어 복구를 중단했습니다.");
        return;
    }
    const auto message = target.id + L"\n" + describeDecision(*assessment->shown) +
        L"\n\n이 장치의 APO 슬롯만 복구하시겠습니까?";
    if (MessageBoxW(window_, message.c_str(), AppName, MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
    {
        log(L"수동 복구 취소");
        return;
    }
    if (!window_) return;

    wchar_t executable[32768]{};
    const auto length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
    const auto sid = recoveryUserSid();
    if (!length || length >= ARRAYSIZE(executable) || sid.empty() ||
        target.id.find_first_of(L"\"\\") != std::wstring::npos)
    {
        repairMessage(L"복구 Helper 실행 경로나 요청을 확인할 수 없습니다.");
        return;
    }
    wchar_t programFiles[32768]{};
    DWORD pathSize = sizeof(programFiles);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion",
            L"ProgramFilesDir", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
            nullptr, programFiles, &pathSize) != ERROR_SUCCESS)
    {
        repairMessage(L"Program Files 경로를 확인할 수 없습니다.");
        return;
    }
    auto protectedPath = std::filesystem::path(programFiles);
    for (const auto* component : {L"personalAPO-Dev", L"bin", L"PersonalApoRecovery.exe"})
    {
        protectedPath /= component;
        const auto attributes = GetFileAttributesW(protectedPath.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || attributes & FILE_ATTRIBUTE_REPARSE_POINT)
        {
            repairMessage(L"승인된 보호 경로에 복구 Helper를 배치하십시오.");
            return;
        }
    }
    const auto path = protectedPath.wstring();
    const auto workingDirectory = protectedPath.parent_path().wstring();
    const auto args = std::wstring(L"restore-slots ") +
        (target.direction == Direction::input ? L"input " : L"output ") + L"\"" + target.id +
        L"\" " + sid;
    SHELLEXECUTEINFOW launch{};
    launch.cbSize = sizeof(launch);
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    launch.hwnd = window_;
    launch.lpVerb = L"runas";
    launch.lpFile = path.c_str();
    launch.lpDirectory = workingDirectory.c_str();
    launch.lpParameters = args.c_str();
    launch.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&launch) || !launch.hProcess)
    {
        repairMessage(GetLastError() == ERROR_CANCELLED ? L"관리자 승인 취소" : L"복구 Helper 실행 실패");
        return;
    }
    if (!window_)
    {
        CloseHandle(launch.hProcess);
        return;
    }
    recoveryProcess_ = launch.hProcess;
    if (!RegisterWaitForSingleObject(&recoveryWait_, recoveryProcess_, recoveryDone, window_,
            INFINITE, WT_EXECUTEONLYONCE))
        repairMessage(L"복구 결과 알림을 등록하지 못했습니다. 상태 새로 고침에서 확인하십시오.");
}

void CALLBACK Manager::recoveryDone(void* context, BOOLEAN)
{
    PostMessageW(static_cast<HWND>(context), RecoveryFinishedMessage, 0, 0);
}

void Manager::closeRecoveryHandles()
{
    if (recoveryWait_) UnregisterWaitEx(std::exchange(recoveryWait_, nullptr), INVALID_HANDLE_VALUE);
    if (recoveryProcess_) CloseHandle(std::exchange(recoveryProcess_, nullptr));
}

void Manager::finishRepair()
{
    if (!recoveryProcess_ || WaitForSingleObject(recoveryProcess_, 0) != WAIT_OBJECT_0) return;
    DWORD code{};
    const bool gotResult = GetExitCodeProcess(recoveryProcess_, &code) != FALSE;
    closeRecoveryHandles();
    const wchar_t* message = L"복구 결과를 확인할 수 없습니다.";
    if (gotResult)
    {
        using manager::RepairResult;
        switch (static_cast<RepairResult>(code))
        {
        case RepairResult::success: message = L"APO 슬롯 복구 확인. 실제 음향 처리는 미검증입니다."; break;
        case RepairResult::cancelled: message = L"수동 복구 취소."; break;
        case RepairResult::busy: message = L"다른 복구 요청이 진행 중입니다."; break;
        case RepairResult::notSelected: message = L"동일 계정의 적용 대상 설정을 확인할 수 없습니다."; break;
        case RepairResult::inactive: message = L"활성 장치 또는 장치 방향을 확인할 수 없습니다."; break;
        case RepairResult::prerequisites: message = L"APO 전역 등록, 설정 파일 또는 장치 설치 기록을 확인할 수 없습니다."; break;
        case RepairResult::unclearMode: message = L"이전 설치 모드를 확인할 수 없습니다."; break;
        case RepairResult::conflictingSlot: message = L"슬롯 충돌, 처리 모드 또는 쓰기 권한 문제로 복구를 시작하지 못했습니다."; break;
        case RepairResult::rolledBack: message = L"복구 실패. 변경 대상 슬롯을 원상복구했습니다."; break;
        case RepairResult::rollbackFailed: autoRecovery_.stop(); message = L"복구 실패. 슬롯 원상복구를 확인할 수 없습니다."; break;
        default: break;
        }
    }
    refreshStatus({});
    repairMessage(message);
}

std::wstring Manager::autoStatus(const manager::Target& target, manager::Decision decision,
    std::uint64_t now, bool emptySlots)
{
    using namespace manager;
    if (!autoEnabled_) return {};
    if (decision.state != DryRunState::candidate) return {};
    if (decision.faults != SlotMissing) return L"보류 · 설정 파일 문제";
    if (!knownMode(target.observedSlots, target.direction == Direction::input))
        return L"보류 · 이전 설치 모드 확인 불가";
    if (!emptySlots) return L"보류 · FX 키 조회 불가 또는 기존 슬롯 값 존재";
    if (recoveryProcess_) return L"대기 · 수동 복구 진행 중";

    switch (autoRecovery_.begin(target, now))
    {
    case AutoState::ready:
    {
        const auto global = readAudioStatus(nullptr, true);
        const wchar_t* blocked = global.registration != Registration::present || global.config != Presence::found
            ? L"전역 등록 또는 설정 파일 재확인 실패"
            : previewSlotRepair(notifications_.enumerator(), target);
        autoRecovery_.finish(blocked ? RepairResult::prerequisites : RepairResult::success, true);
        if (blocked)
        {
            log(std::wstring(L"자동 복구 Dry-run 차단 · ") + target.id + L" · " + blocked);
            return std::wstring(L"보류 · ") + blocked;
        }
        return L"검증 통과 · 슬롯 복구 조건 확인 (Dry-run)";
    }
    case AutoState::previewed: return L"검증 통과 · 슬롯 복구 조건 확인 (Dry-run)";
    case AutoState::completed: return L"등록 복구 확인";
    case AutoState::running: return L"대기 · 다른 복구 진행 중";
    case AutoState::cooldown: return L"보류 · 재확인 간격 제한";
    case AutoState::paused: return L"일시 중단 · 재확인 한도 도달";
    case AutoState::stopped: return L"중단 · 이전 원상복구 실패";
    }
    return {};
}

void Manager::updateRecovery(const manager::AudioStatus& snapshot)
{
    using namespace manager;
    assessments_.erase(std::remove_if(assessments_.begin(), assessments_.end(), [&](const auto& entry) {
        return std::find(targets_.begin(), targets_.end(), entry.target) == targets_.end();
    }), assessments_.end());

    autoRecovery_.retain(targets_);
    status_ += autoEnabled_ ? L"\n\n자동 복구 검증: 켜짐 (Dry-run)" : L"\n\n자동 복구 검증: 꺼짐";
    if (autoRecovery_.stopped()) status_ += L"\n자동 복구 검증 중단 · 원상복구 실패";
    status_ += L"\nAPO 적용 대상 · Dry-run";
    if (!settings_.loaded()) status_ += L"\n  적용 대상 설정을 읽을 수 없어 판단 및 편집 중지";
    else if (targets_.empty()) status_ += L"\n  지정된 대상 없음 (모든 장치 판단 제외)";
    const auto now = GetTickCount64();
    unsigned nextDelay = 0;
    for (const auto& target : targets_)
    {
        auto assessment = std::find_if(assessments_.begin(), assessments_.end(), [&](const auto& entry) {
            return entry.target == target;
        });
        if (assessment == assessments_.end())
        {
            assessments_.push_back({target, {}, {}, {}});
            assessment = std::prev(assessments_.end());
        }
        const auto& list = devicesFor(snapshot, target.direction);
        const auto device = std::find_if(list.active.begin(), list.active.end(), [&](const auto& entry) {
            return entry.id == target.id;
        });
        const bool active = device != list.active.end();
        const auto connection = active ? Presence::found : (list.complete ? Presence::missing : Presence::unknown);
        const auto slot = active ? device->apoBinding : Presence::unknown;
        const auto decision = assessment->check.observe(assessRecovery(true, connection,
            snapshot.registration, slot, snapshot.config), now);
        const std::wstring name = active && !device->name.empty() ? device->name : target.id;
        const auto line = std::wstring(directionLabel(target.direction)) + L" " + name + L": " + describeDecision(decision);
        status_ += L"\n  " + line;
        if (!assessment->shown || !(*assessment->shown == decision)) log(L"Dry-run " + line);
        assessment->shown = decision;
        if (decision.state == DryRunState::registered && active && device->observedSlots &&
            device->observedSlots == target.observedSlots)
            autoRecovery_.healthy(target);
        if (decision.state == DryRunState::disconnected) autoRecovery_.disconnected(target);
        const auto automation = autoStatus(target, decision, now, active && device->emptyFxSlots);
        if (!automation.empty())
        {
            status_ += L"\n    자동 복구: " + automation;
            if (assessment->autoStatus != automation && (automation.find(L"검증 통과") == 0 || automation.find(L"일시 중단") == 0))
                log(L"자동 복구 " + name + L" · " + automation);
        }
        assessment->autoStatus = automation;

        const auto delay = assessment->check.remainingMs(now);
        if (delay && (!nextDelay || delay < nextDelay)) nextDelay = delay;
    }
    if (!targets_.empty()) status_ += L"\n  목록에 없는 장치는 판단 제외";
    KillTimer(window_, RecoveryTimer);
    if (nextDelay && !SetTimer(window_, RecoveryTimer, nextDelay, nullptr))
        log(L"Dry-run 재확인 타이머를 설정하지 못했습니다.");
}
}
