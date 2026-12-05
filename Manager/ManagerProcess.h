#pragma once
#include "AudioStatus.h"
#include "UiSnapshot.h"
#include "UiMessage.h"
#include "AutoRecovery.h"
#include "TargetSettings.h"
#include "DeviceNotifications.h"
#include "EditorProcess.h"
#include "Tray.h"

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
};

class Manager
{
public:
    int run(HINSTANCE instance, HANDLE ready, bool showEditor);

private:
    bool start(HINSTANCE instance);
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

    void toggleTarget(const manager::Target& target);

    void showRecoveryMenu(POINT point);

    void repairMessage(const wchar_t* message);

    void startRepair(const manager::Target& target);

    static void CALLBACK recoveryDone(void* context, BOOLEAN);

    void closeRecoveryHandles();

    void finishRepair();

    void processChanges();

    void refreshStatus(std::wstring reason);

    std::wstring autoStatus(const manager::Target& target, manager::Decision decision,
        std::uint64_t now, bool emptySlots);

    void updateRecovery(const manager::AudioStatus& snapshot);

    void log(std::wstring text);
    void publishStatus();

    HANDLE recoveryProcess_{};
    HANDLE recoveryWait_{};
    HWND window_{};
    UINT taskbarCreated_{};
    manager::DeviceNotifications notifications_;
    manager::Tray tray_;
    std::wstring status_ = L"아직 상태를 확인하지 않았습니다.";
    manager::DeviceTracker outputTracker_;
    manager::DeviceTracker inputTracker_;
    std::wstring registrationAndConfig_;
    std::vector<std::wstring> lastDiagnostics_;
    std::deque<std::wstring> log_;
    manager::TargetSettings settings_;
    bool autoEnabled_{};
    manager::AutoRecovery autoRecovery_;
    std::vector<manager::Target> targets_;
    std::vector<TargetAssessment> assessments_;
    manager::AudioStatus latest_;
    bool closing_{};
    manager::EditorProcess editor_;
    manager::UiSnapshot uiSnapshot_;
};
}
