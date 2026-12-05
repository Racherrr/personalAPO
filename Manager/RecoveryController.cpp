#include "ManagerProcess.h"
#include "RecoveryAuthorization.h"
#include "IdentityProperties.h"
#include "SlotRepair.h"
#include "Reconstruction.h"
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
    if (!enabling && existing->intent != RegistrationIntent::legacy)
    {
        repairMessage(L"등록 의도는 장치 관리에서 변경하세요. 기존 장치 기록을 유지합니다.");
        return;
    }
    if (enabling)
    {
        Target added = target;
        Microsoft::WRL::ComPtr<IMMDevice> endpoint;
        if (notifications_.enumerator() && SUCCEEDED(notifications_.enumerator()->GetDevice(target.id.c_str(), endpoint.GetAddressOf())))
            added.identity = readIdentity(endpoint.Get());
        if (!TargetSettings::assignLogicalId(added)) { repairMessage(L"장치 식별자를 생성하지 못했습니다."); return; }
        next.push_back(std::move(added));
    }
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
    std::vector<std::pair<Target, bool>> candidates;
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    for (const auto& entry : assessments_)
    {
        const bool reconstruct = entry.reconstruction != ReconstructionCase::none;
        if (!reconstruct && (!entry.shown || entry.shown->state != DryRunState::candidate)) continue;
        const auto& records = devicesFor(latest_, entry.target.direction).active;
        const auto endpoint = std::find_if(records.begin(), records.end(), [&](const auto& device) {
            return device.id == entry.target.id;
        });
        const auto caption = std::wstring(directionLabel(entry.target.direction)) + L" " +
            (endpoint == records.end() || endpoint->name.empty() ? entry.target.id : endpoint->name) +
            L" · " + (reconstruct ? L"등록 재구성 미리보기" : describeDecision(*entry.shown));
        if (AppendMenuW(menu, MF_STRING, FirstRecoveryCommand + candidates.size(), caption.c_str()))
            candidates.emplace_back(entry.target, reconstruct);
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
    {
        const auto& candidate = candidates[command - FirstRecoveryCommand];
        startRepair(candidate.first, false, candidate.second);
    }
    else if (command >= FirstTargetCommand && command - FirstTargetCommand < choices.size())
        toggleTarget(choices[command - FirstTargetCommand]);
}

void Manager::repairMessage(const wchar_t* message)
{
    log(message);
    publishStatus();
    MessageBoxW(window_, message, AppName, MB_OK | MB_ICONINFORMATION);
}

void Manager::offerApproval()
{
    if (!scheduled_ || !autoEnabled_ || closing_ || recoveryProcess_ || launching_) { scheduled_.reset(); return; }
    const Target target = *scheduled_;
    scheduled_.reset();
    auto it = std::find(targets_.begin(), targets_.end(), target);
    if (it == targets_.end() || !it->canOfferApproval()) return;
    auto next = targets_;
    next[static_cast<size_t>(it - targets_.begin())].transaction = L"offered";
    if (!settings_.save(next, autoEnabled_)) { log(L"Could not persist recovery prompt suppression"); return; }
    targets_ = std::move(next);
    launching_ = true;
    startRepair(target, true);
    launching_ = false;
    if (!recoveryProcess_ && window_) PostMessageW(window_, RegistryWatcher::message, 0, 0);
}

void Manager::startRepair(const manager::Target& target, bool approval, bool reconstruct)
{
    using namespace manager;
    if (recoveryProcess_) return;
    const auto assessment = std::find_if(assessments_.begin(), assessments_.end(), [&](const auto& entry) {
        return entry.target == target;
    });
    if (!reconstruct && (assessment == assessments_.end() || !assessment->shown ||
        assessment->shown->state != DryRunState::candidate || assessment->shown->faults != SlotMissing))
    {
        repairMessage(L"슬롯만 누락된 복구 후보가 아닙니다. 설정 파일과 최근 상태를 확인하십시오.");
        return;
    }
    if (target.intent != RegistrationIntent::registered)
    {
        repairMessage(L"장치 관리에서 장치 등록과 보호된 복구 기록을 먼저 확인하세요.");
        return;
    }
    if (reconstruct && !reconstructableMode(target.direction, target.observedSlots))
    {
        repairMessage(L"수동 관리 필요 · 확인된 Render SFX/MFX 또는 SFX/EFX 구성이 아닙니다.");
        return;
    }
    if (!reconstruct && !knownMode(target.observedSlots, target.direction == Direction::input))
    {
        repairMessage(L"이전에 확인한 설치 모드가 없어 복구를 중단했습니다.");
        return;
    }
    if (!window_) return;
    if (!reconstruct)
        if (const auto* reason = previewSlotRepair(notifications_.enumerator(), target))
        {
            repairMessage(reason);
            return;
        }

    const auto sid = recoveryUserSid();
    const auto directory = authorization::bin();
    const auto protectedPath = directory / L"PersonalApoRecovery.exe";
    if (sid.empty() || directory.empty() || !authorization::protectedObject(protectedPath))
    {
        repairMessage(L"복구 Helper 보호 경로 또는 사용자 계정을 확인할 수 없습니다.");
        return;
    }
    const auto receiptPath = authorization::receiptPath(directory, target.identity.guid,
        target.direction == Direction::input);
    authorization::Receipt receipt;
    if (!authorization::recoveryUnblocked(directory) || !authorization::load(receiptPath, receipt) ||
        !authorization::available(receipt))
    {
        repairMessage(L"수동 관리 필요 · 보호된 복구 기록, 설치 상태 또는 재시도 한도를 확인하세요.");
        return;
    }
    std::wstring token;
    if (reconstruct)
    {
        std::wstring reason;
        const auto plan = planReconstruction(notifications_.enumerator(), target, receipt, reason);
        if (!plan) { repairMessage(reason.c_str()); return; }
        const auto preview = plan->summary + L"\n\n관리자 확인 단계로 진행할까요?";
        if (MessageBoxW(window_, preview.c_str(), L"등록 재구성 미리보기", MB_YESNO | MB_DEFBUTTON2 |
                MB_ICONINFORMATION) != IDYES || !window_ || closing_ || recoveryProcess_ || launching_) return;
        token = L" " + plan->token();
    }
    else
    {
        const auto* live = identityFor(target.id);
        if (!live || !authorization::bound(receipt, target.observedSlots, target.id, target.identity.guid, *live))
        {
            repairMessage(L"보호된 복구 기록과 장치 설치 상태가 일치하지 않습니다.");
            return;
        }
    }
    const auto path = protectedPath.wstring();
    const auto workingDirectory = directory.wstring();
    const auto args = std::wstring(reconstruct ? L"reconstruct-r2 " : approval ? L"approve-r1 " : L"restore-slots ") +
        (target.direction == Direction::input ? L"input " : L"output ") + quoteRecoveryArgument(target.id) +
        L" " + sid + token;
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
        const bool cancelled = GetLastError() == ERROR_CANCELLED;
        if (approval && cancelled)
        {
            log(L"자동 복구 관리자 승인 취소");
            publishStatus();
        }
        else repairMessage(cancelled ? L"관리자 승인 취소" : L"복구 Helper 실행 실패");
        return;
    }
    if (!window_)
    {
        CloseHandle(launch.hProcess);
        return;
    }
    if (approval) activeApproval_ = target;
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
    auto approval = std::exchange(activeApproval_, std::nullopt);
    if (approval && gotResult && code == static_cast<DWORD>(RepairResult::rolledBack))
    {
        auto next = targets_;
        auto it = std::find(next.begin(), next.end(), *approval);
        if (it != next.end() && it->transaction == L"offered")
        {
            it->transaction.clear();
            if (settings_.save(next, autoEnabled_))
            {
                targets_ = std::move(next);
                SetTimer(window_, RetryTimer, 31000, nullptr);
            }
        }
    }
    const wchar_t* message = L"복구 결과를 확인할 수 없습니다.";
    if (gotResult)
    {
        using manager::RepairResult;
        switch (static_cast<RepairResult>(code))
        {
        case RepairResult::success: message = L"APO 슬롯 복구 확인. 실제 음향 처리는 미검증입니다."; break;
        case RepairResult::restartFailed: message = L"슬롯 등록 복구 확인. 오디오 서비스 재시작 실패."; break;
        case RepairResult::postRestartUnknown: message = L"서비스 재시작 후 슬롯 재확인 실패."; break;
        case RepairResult::cancelled: message = L"수동 복구 취소."; break;
        case RepairResult::busy: message = L"다른 복구 요청이 진행 중입니다."; break;
        case RepairResult::notSelected: message = L"동일 계정의 적용 대상 설정을 확인할 수 없습니다."; break;
        case RepairResult::inactive: message = L"활성 장치 또는 장치 방향을 확인할 수 없습니다."; break;
        case RepairResult::prerequisites: message = L"APO 전역 등록, 설정 파일 또는 장치 설치 기록을 확인할 수 없습니다."; break;
        case RepairResult::unclearMode: message = L"이전 설치 모드를 확인할 수 없습니다."; break;
        case RepairResult::conflictingSlot: message = L"슬롯 충돌, 처리 모드 또는 쓰기 권한 문제로 복구를 시작하지 못했습니다."; break;
        case RepairResult::planChanged: message = L"등록 상태 또는 설치 기록이 바뀌었습니다. 미리보기에서 다시 확인하세요."; break;
        case RepairResult::rolledBack: message = L"복구 실패. 변경 대상 슬롯을 원상복구했습니다."; break;
        case RepairResult::rollbackFailed: autoRecovery_.stop(); message = L"복구 실패. 슬롯 원상복구를 확인할 수 없습니다."; break;
        default: break;
        }
    }
    if (approval && gotResult && code == static_cast<DWORD>(RepairResult::cancelled))
    {
        log(L"자동 복구 요청 취소");
        refreshStatus({});
        return;
    }
    refreshStatus({});
    repairMessage(message);
}

std::wstring Manager::autoStatus(const manager::Target& target, manager::Decision decision,
    std::uint64_t, bool emptySlots)
{
    using namespace manager;
    if (!autoEnabled_ || target.intent != RegistrationIntent::registered)
    {
        if (decision.state == DryRunState::candidate && decision.faults == SlotMissing)
        {
            if (!knownMode(target.observedSlots, target.direction == Direction::input) || !emptySlots)
                return L"R2 · 설치 모드 또는 슬롯 수동 확인";
            const auto* blocked = previewSlotRepair(notifications_.enumerator(), target);
            return blocked ? std::wstring(L"수동 확인 필요 · ") + blocked : L"R1 조건 확인 · 읽기 전용";
        }
        return {};
    }
    if (decision.state != DryRunState::candidate) return {};
    if (decision.faults != SlotMissing) return L"보류 · 설정 파일 문제";
    if (!knownMode(target.observedSlots, target.direction == Direction::input))
        return slotMode(target.observedSlots, target.direction == Direction::input) == SlotMode::captureSfxManual ?
            L"입력 SFX (FX 5) · 수동 관리" : L"보류 · 이전 설치 모드 확인 불가";
    if (!emptySlots) return L"R2 · 기존 슬롯 또는 조회 불가. 장치 관리에서 확인";
    if (recoveryProcess_) return L"대기 · 수동 복구 진행 중";

    if (autoRecovery_.stopped()) return L"중단 · 원상복구 실패";
    if (!target.canOfferApproval()) return L"승인 요청 처리됨 · 같은 이상에 대한 재요청 보류";
    const auto reason = previewSlotRepair(notifications_.enumerator(), target);
    if (reason) return std::wstring(L"수동 확인 필요 · ") + reason;
    const auto dir = authorization::bin();
    if (!authorization::recoveryUnblocked(dir)) return L"복구 차단 · 보호된 설치 또는 이전 작업 상태 확인 필요";
    const auto path = authorization::receiptPath(dir, target.identity.guid, target.direction == Direction::input);
    authorization::Receipt record;
    const auto* live = identityFor(target.id);
    if (!live || !authorization::protectedObject(dir / L"PersonalApoRecovery.exe") || !authorization::load(path, record) ||
        !authorization::bound(record, target.observedSlots, target.id, target.identity.guid, *live))
        return L"수동 확인 필요 · 보호된 Helper 또는 관리자 등록 기록 불일치";
    if (!authorization::available(record))
    {
        const auto seconds = authorization::utcSeconds();
        if (record.attempts < 2 && seconds >= record.last && seconds - record.last < 30)
            SetTimer(window_, RetryTimer, static_cast<UINT>((30 - (seconds - record.last)) * 1000), nullptr);
        return L"복구 보류 · 보호된 재시도 간격 또는 횟수 제한";
    }
    if (!scheduled_ && !launching_ && !recoveryProcess_)
    {
        scheduled_ = target;
        if (!PostMessageW(window_, ApprovalMessage, 0, 0)) scheduled_.reset();
    }
    return L"R1 · 관리자 승인 대기";

}

const DeviceIdentity* Manager::identityFor(const std::wstring& id)
{
    auto cached = identities_.find(id);
    if (cached == identities_.end())
    {
        if (identities_.size() >= TargetLimit * 4) return nullptr;
        Microsoft::WRL::ComPtr<IMMDevice> device;
        if (!notifications_.enumerator() || FAILED(notifications_.enumerator()->GetDevice(id.c_str(), device.GetAddressOf()))) return nullptr;
        cached = identities_.emplace(id, readIdentity(device.Get())).first;
    }
    return &cached->second;
}

void Manager::updateRecovery(manager::AudioStatus& snapshot)
{
    using namespace manager;
    // Healthy, uniquely matched endpoints may supplement local records only.
    std::vector<Target> enrichedTargets;
    assessments_.erase(std::remove_if(assessments_.begin(), assessments_.end(), [&](const auto& entry) {
        return std::find(targets_.begin(), targets_.end(), entry.target) == targets_.end();
    }), assessments_.end());

    autoRecovery_.retain(targets_);
    status_ += autoEnabled_ ? L"\n\n자동 복구: 승인 후 복구" : L"\n\n자동 복구: 사용 안 함";
    if (autoRecovery_.stopped()) status_ += L"\n자동 복구 검증 중단 · 원상복구 실패";
    status_ += L"\nAPO 등록 의도 및 복구 판단";
    if (!settings_.loaded()) status_ += L"\n  적용 대상 설정을 읽을 수 없어 판단 및 편집 중지";
    else if (targets_.empty()) status_ += L"\n  지정된 대상 없음 (모든 장치 판단 제외)";
    const auto now = GetTickCount64();
    unsigned nextDelay = 0;
    std::optional<std::filesystem::path> protectedBin;
    for (auto& target : targets_)
    {
        auto assessment = std::find_if(assessments_.begin(), assessments_.end(), [&](const auto& entry) {
            return entry.target == target;
        });
        if (assessment == assessments_.end())
        {
            assessments_.push_back({target, {}, {}, {}});
            assessment = std::prev(assessments_.end());
        }
        assessment->target = target;
        auto& list = target.direction == Direction::input ? snapshot.inputs : snapshot.outputs;
        const auto device = std::find_if(list.active.begin(), list.active.end(), [&](const auto& entry) {
            return entry.id == target.id;
        });
        const bool active = device != list.active.end();
        const auto connection = active ? Presence::found : (list.complete ? Presence::missing : Presence::unknown);
        bool identityConflict = false;
        if (active && !target.identity.guid.empty())
        {
            const auto* live = identityFor(device->id);
            if (live) device->identity = *live;
            identityConflict = !live || matchIdentity(true, true, target.identity, *live) != IdentityMatch::exact;
        }
        const auto slot = active && !identityConflict ? device->apoBinding : Presence::unknown;
        const bool sameActiveIdentity = list.complete && active && !identityConflict &&
            !target.identity.guid.empty() && device->guid == target.identity.guid &&
            std::count_if(list.active.begin(), list.active.end(), [&](const auto& item) {
                return item.id == target.id || item.guid == device->guid;
            }) == 1;
        if (slot == Presence::found && sameActiveIdentity && target.selected() && device->identity)
        {
            auto supplemented = target;
            bool enriched = false;
            if (rememberIdentity(supplemented.identity, *device->identity, &enriched) && enriched)
                enrichedTargets.push_back(std::move(supplemented));
        }
        const bool intended = target.selected();
        const auto decision = assessment->check.observe(assessRecovery(intended, connection,
            snapshot.registration, slot, snapshot.config), now);
        const std::wstring name = active && !device->name.empty() ? device->name : target.id;
        assessment->reconstruction = classifyReconstruction(target, sameActiveIdentity, slot,
            active ? device->observedSlots : 0, active && device->emptyFxSlots);
        if (sameActiveIdentity && target.selected() && target.intent == RegistrationIntent::registered &&
            snapshot.registration == Registration::present && knownMode(target.observedSlots, target.direction == Direction::input))
        {
            if (!protectedBin) protectedBin = authorization::bin();
            authorization::Receipt record;
            const auto path = authorization::receiptPath(*protectedBin, target.identity.guid,
                target.direction == Direction::input);
            if (!device->identity || !authorization::load(path, record) ||
                !authorization::bound(record, target.observedSlots, target.id, target.identity.guid, *device->identity))
                assessment->reconstruction = ReconstructionCase::manual;
        }
        const auto line = std::wstring(directionLabel(target.direction)) + L" " + name + L": " +
            (assessment->reconstruction == ReconstructionCase::partialModernRender ? L"등록 재구성 필요 · 미리보기에서 확인" :
             assessment->reconstruction == ReconstructionCase::manual ? L"수동 관리 필요 · 등록 및 설치 이력 확인" :
             describeDecision(decision));
        status_ += L"\n  " + line;
        if (slot == Presence::found && target.direction == Direction::input)
        {
            const auto mode = slotMode(device->observedSlots, true);
            if (mode == SlotMode::captureSfxManual) status_ += L" · 입력 SFX (FX 5) 등록 확인 / 수동 관리";
            else if (mode == SlotMode::unsupported || mode == SlotMode::unspecified)
                status_ += L" · 입력 슬롯 조합 확인 필요 / 수동 관리";
        }
        if (identityConflict) status_ += L" · 장치 식별 불일치 또는 조회 실패";
        if (target.pendingRegistration()) status_ += L" · 등록 작업 결과 재확인 필요";
        if (target.intent == RegistrationIntent::unregistered) status_ += L" · 사용자 등록 해제";
        if (!assessment->shown || !(*assessment->shown == decision)) log(L"Dry-run " + line);
        assessment->shown = decision;
        if (decision.state == DryRunState::registered && active && device->observedSlots &&
            device->observedSlots == target.observedSlots)
        {
            autoRecovery_.healthy(target);
            if (target.transaction == L"offered" && !launching_ && !recoveryProcess_)
            {
                target.transaction.clear();
                if (!settings_.save(targets_, autoEnabled_)) target.transaction = L"offered";
            }
        }
        if (decision.state == DryRunState::disconnected)
        {
            autoRecovery_.disconnected(target);
            if (!target.identity.guid.empty() && notifications_.enumerator())
            {
                MigrationCandidates candidates;
                // Where supported Core Audio may resolve the saved Stable ID directly.
                // Enumerating the bounded active list also detects non-unique matches.
                Microsoft::WRL::ComPtr<IMMDevice> resolved;
                std::wstring resolvedId;
                if (!target.identity.stable.empty() && SUCCEEDED(notifications_.enumerator()->GetDevice(
                    target.identity.stable.c_str(), resolved.GetAddressOf())))
                {
                    LPWSTR raw{};
                    if (SUCCEEDED(resolved->GetId(&raw)) && raw) resolvedId = raw;
                    CoTaskMemFree(raw);
                }
                for (const auto& endpoint : list.active)
                {
                    const auto* identity = identityFor(endpoint.id);
                    if (!identity) continue;
                    const auto match = matchIdentity(true, false, target.identity, *identity);
                    const bool resolutionConflict = match == IdentityMatch::stableCandidate &&
                        !resolvedId.empty() && resolvedId != endpoint.id;
                    const bool mapped = std::find(targets_.begin(), targets_.end(),
                        Target{target.direction, endpoint.id}) != targets_.end();
                    candidates.observe(match, resolutionConflict || mapped, endpoint.name);
                }
                if (candidates.blocked) status_ += L" · R3 매핑 충돌. 기존 장치 기록 유지";
                else if (candidates.count == 1) status_ += L" · R3 수동 확인 후보: " + candidates.name;
                else if (candidates.count > 1) status_ += L" · R3 후보가 여러 개입니다. 자동 이전 보류";
            }
        }
        const auto automation = assessment->reconstruction == ReconstructionCase::none ?
            autoStatus(target, decision, now, active && device->emptyFxSlots) : std::wstring{};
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
    if (!enrichedTargets.empty())
    {
        auto next = targets_;
        for (const auto& enriched : enrichedTargets)
            std::find(next.begin(), next.end(), enriched)->identity = enriched.identity;
        if (settings_.save(next, autoEnabled_)) targets_ = std::move(next);
        else status_ += L"\n  장치 식별 보완 정보 저장 실패";
    }
    if (!targets_.empty()) status_ += L"\n  목록에 없는 장치는 판단 제외";
    KillTimer(window_, RecoveryTimer);
    if (nextDelay && !SetTimer(window_, RecoveryTimer, nextDelay, nullptr))
        log(L"Dry-run 재확인 타이머를 설정하지 못했습니다.");
}
}
