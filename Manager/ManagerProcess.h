#pragma once
#include "AudioStatus.h"
#include "UiSnapshot.h"
#include "UiMessage.h"
#include "CycleShortcut.h"
#include "AutoRecovery.h"
#include "BootPolicy.h"
#include "TargetSettings.h"
#include "DeviceNotifications.h"
#include "EditorProcess.h"
#include "Tray.h"
#include "RegistryWatcher.h"
#include "ReconstructionRules.h"
#include "EndpointMigration.h"

#include <deque>
#include <optional>

namespace manager
{
inline constexpr wchar_t AppName[] = L"personalAPO Manager";

struct TargetAssessment
{
    manager::Target target;
    manager::RecoveryCheck check;
    std::optional<manager::Decision> shown;
    std::wstring autoStatus;
    ReconstructionCase reconstruction{ReconstructionCase::none};
    bool migration{};
};

class Manager
{
public:
    int run(HINSTANCE instance, HANDLE ready, bool showEditor);

private:
    bool start(HINSTANCE instance, bool background);
    static constexpr UINT FirstRecoveryCommand = 10000;
    static constexpr UINT FirstTargetCommand = 100;
    static constexpr UINT_PTR RecoveryTimer = 2;
    static constexpr UINT RecoveryFinishedMessage = WM_APP + 3;
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void openUi(const std::wstring& request);

    void showMenu(POINT point);

    void closeApplication();

    std::vector<manager::Target> appendTargetMenu(HMENU menu) const;

    bool recordIntent(HWND sender, const COPYDATASTRUCT* data);
    UINT handleMigration(HWND sender, const COPYDATASTRUCT& data);
    void openMigration(const Target& target);
    std::optional<Endpoint> migrationDestination(const Target& target, const AudioStatus& status, bool fresh, bool* ambiguous = nullptr);
    std::optional<MigrationTicket> migration_;
    static constexpr UINT_PTR MigrationTimer = 5;
    void toggleTarget(const manager::Target& target);

    void showRecoveryMenu(POINT point);

    void repairMessage(const wchar_t* message);

    static constexpr UINT ApprovalMessage = WM_APP + 9;
    void offerApproval();
    void startRepair(const manager::Target& target, bool approval = false, bool reconstruct = false);
    bool launching_{};
    std::optional<Target> scheduled_, activeApproval_;

    static void CALLBACK recoveryDone(void* context, BOOLEAN);

    void closeRecoveryHandles();

    void finishRepair();

    void queueAudioRefresh();
    void processChanges();

    void refreshStatus(std::wstring reason);

    std::wstring autoStatus(const manager::Target& target, manager::Decision decision,
        std::uint64_t now, bool emptySlots);

    void updateRecovery(manager::AudioStatus& snapshot);
    const DeviceIdentity* identityFor(const std::wstring& id);

    void log(std::wstring text);
    void publishStatus();

    HANDLE recoveryProcess_{};
    HANDLE recoveryWait_{};
    HWND window_{};
    UINT taskbarCreated_{};
    manager::DeviceNotifications notifications_;
    std::map<std::wstring, DeviceIdentity> identities_;
    RegistryWatcher registry_;
    bool refreshQueued_{}, registryDirty_{}, registryComplete_{true};
    manager::Tray tray_;
    std::wstring status_ = L"아직 상태를 확인하지 않았습니다.";
    manager::DeviceTracker outputTracker_;
    manager::DeviceTracker inputTracker_;
    std::wstring registrationAndConfig_;
    std::vector<std::wstring> lastDiagnostics_;
    std::deque<std::wstring> log_;
    manager::TargetSettings settings_;
    bool autoEnabled_{};
    boot::StartupOffer startupOffer_;
    manager::AutoRecovery autoRecovery_;
    std::vector<manager::Target> targets_;
    std::vector<TargetAssessment> assessments_;
    manager::AudioStatus latest_;
    bool closing_{};
    CycleBinding cycle_;
    CyclePress press_;
    bool watchingKeys_{};
    void dispatchCycle();
    UiReply changeCycle(CycleShortcut next, bool persist = true);
    unsigned pendingCycles_{};
    manager::EditorProcess editor_;
    manager::UiSnapshot uiSnapshot_;
};
}
