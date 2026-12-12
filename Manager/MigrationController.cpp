#include "ManagerProcess.h"
#include "BootState.h"
#include "IdentityProperties.h"
#include "MigrationJournal.h"
#include "RecoveryAuthorization.h"
#include "SlotRepair.h"
#include "TargetFormat.h"
#include <algorithm>

namespace manager
{
namespace { constexpr UINT TicketLifetimeMs = 10 * 60 * 1000; }
std::optional<Endpoint> Manager::migrationDestination(const Target& target, const AudioStatus& status, bool fresh, bool* ambiguous)
{
    if (!migrationSource(target)) return std::nullopt;
    const auto& list = target.direction == Direction::input ? status.inputs : status.outputs;
    if (!list.complete) return std::nullopt;
    std::optional<Endpoint> candidate;
    for (const auto& endpoint : list.active)
    {
        if (!targetFormat::validId(endpoint.id) || !targetFormat::validGuid(endpoint.guid)) return std::nullopt;
        // A live original endpoint always wins, even if a second device matches.
        if (samePnpId(target.identity.guid, endpoint.guid) && endpoint.id == target.id) return std::nullopt;
        DeviceIdentity identity;
        if (fresh)
        {
            Microsoft::WRL::ComPtr<IMMDevice> device;
            if (!notifications_.enumerator() ||
                FAILED(notifications_.enumerator()->GetDevice(endpoint.id.c_str(), device.GetAddressOf())) ||
                !eligible(device.Get(), target.direction) || !sameEndpointId(device.Get(), endpoint.id)) return std::nullopt;
            identity = readIdentity(device.Get());
        }
        else if (const auto* cached = identityFor(endpoint.id)) identity = *cached;
        if (!samePnpId(endpoint.guid, identity.guid)) return std::nullopt;
        if (!migrationEvidence(target, endpoint.id, identity)) continue;
        if (considerMigration(candidate.has_value(), mappedElsewhere(targets_, target, endpoint.id, endpoint.guid)) ==
            MigrationChoice::ambiguous)
        {
            if (ambiguous) *ambiguous = true;
            return std::nullopt;
        }
        candidate = endpoint;
        candidate->identity = std::move(identity);
    }
    return candidate;
}

void Manager::openMigration(const Target& target)
{
    if (target.direction == Direction::output && boot::covers(target.identity.guid))
    {
        repairMessage(L"이 출력 장치를 이전하기 전에 설정에서 부팅 자동 복구를 해제하세요.");
        return;
    }
    if (migration_ || migrationPending() || recoveryProcess_ || launching_)
    {
        repairMessage(L"이전 복구 또는 장치 이전 결과부터 확인하세요.");
        return;
    }
    const auto snapshot = readAudioStatus(notifications_.enumerator(), true);
    const auto replacement = migrationDestination(target, snapshot, true);
    GUID nonce{};
    wchar_t token[39]{};
    if (!replacement || FAILED(CoCreateGuid(&nonce)) || !StringFromGUID2(nonce, token, 39))
    {
        repairMessage(L"같은 장치를 하나로 확인할 수 없습니다. 기존 설정을 보존했습니다.");
        return;
    }
    if (replacement->apoBinding != Presence::found ||
        !knownMode(replacement->observedSlots, target.direction == Direction::input))
    {
        repairMessage(L"교체 장치의 지원되는 APO 등록을 확인할 수 없습니다. Device Selector에서 교체 장치의 현재 상태를 확인하세요.");
        return;
    }
    if (!SetTimer(window_, MigrationTimer, TicketLifetimeMs, nullptr))
    {
        repairMessage(L"장치 이전 미리보기를 시작할 수 없습니다.");
        return;
    }
    migration_ = MigrationTicket{token, target.logicalId, target.id, target.identity.guid,
        replacement->id, replacement->guid, replacement->name, target.direction, GetTickCount64() + TicketLifetimeMs};
    publishStatus();
    openUi(L"--migration");
}

UINT Manager::handleMigration(HWND sender, const COPYDATASTRUCT& data)
{
    if (!sender || sender != editor_.editorWindow() || !data.lpData || data.cbData != 39 * sizeof(wchar_t))
        return MigrationUnavailable;
    const std::wstring packet(static_cast<const wchar_t*>(data.lpData), 39);
    const auto token = packet.substr(1);
    if (!targetFormat::validGuid(token)) return MigrationUnavailable;
    if (packet.front() == L'X')
    {
        if (migration_ && migration_->token == token) { migration_.reset(); KillTimer(window_, MigrationTimer); publishStatus(); }
        return MigrationCancelled;
    }
    const bool committing = packet.front() == L'C';
    if ((!committing && packet.front() != L'P') || !migration_ || migration_->token != token ||
        GetTickCount64() >= migration_->expires || !settings_.loaded() || closing_ || recoveryProcess_ || launching_)
        return MigrationUnavailable;
    // Pin the checked journal against replacement until the mapping save returns.
    const auto journal = committing ? openMigrationJournal(token) : MigrationJournalHandle(nullptr, CloseHandle);
    if (committing ? !journal : migrationPending()) return MigrationUnavailable;

    const auto source = std::find_if(targets_.begin(), targets_.end(), [&](const auto& target) {
        return target.logicalId == migration_->logicalId && target.direction == migration_->direction &&
            target.id == migration_->oldId && target.identity.guid == migration_->oldGuid;
    });
    if (source == targets_.end() || !migrationSource(*source) ||
        (source->direction == Direction::output && boot::covers(source->identity.guid))) return MigrationUnavailable;
    const auto live = readAudioStatus(notifications_.enumerator(), true);
    if (live.registration != Registration::present || live.config != Presence::found) return MigrationUnavailable;
    const auto next = migrationDestination(*source, live, true);
    if (!next || next->id != migration_->newId || next->guid != migration_->newGuid ||
        next->apoBinding != Presence::found || !knownMode(next->observedSlots, source->direction == Direction::input))
        return MigrationUnavailable;
    const auto bin = authorization::bin();
    if (!authorization::recoveryUnblocked(bin)) return MigrationUnavailable;
    authorization::Receipt receipt;
    const auto receiptFile = authorization::receiptPath(bin, next->guid, source->direction == Direction::input);
    if (!hasInstallHistory(endpointPath(next->guid, source->direction == Direction::input)) ||
        !authorization::load(receiptFile, receipt) ||
        !authorization::bound(receipt, next->observedSlots, next->id, next->guid, *next->identity))
        return committing ? MigrationUnavailable : MigrationNeedsReceipt;
    if (GetTickCount64() >= migration_->expires) return MigrationUnavailable;
    if (!committing) return MigrationReady;

    auto changed = targets_;
    auto& migrated = changed[static_cast<size_t>(source - targets_.begin())];
    migrated.id = next->id;
    migrated.identity = *next->identity;
    migrated.observedSlots = next->observedSlots;
    migrated.transaction.clear();
    if (!settings_.save(changed, autoEnabled_)) return MigrationUnavailable;
    targets_ = std::move(changed);
    migration_.reset();
    KillTimer(window_, MigrationTimer);
    log(L"장치 이전 완료 · 등록 확인, 실제 음향은 미검증");
    PostMessageW(window_, RegistryWatcher::message, 0, 0);
    return MigrationCommitted;
}
}
