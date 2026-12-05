#include "ManagerProcess.h"
#include "RecoveryAuthorization.h"
#include <objbase.h>
#include <shellapi.h>
#include <cwchar>
#include <utility>

namespace manager
{
namespace
{
constexpr auto WindowClass = manager::ManagerWindowClass;
constexpr wchar_t MutexName[] = L"Local\\personalAPO.Manager.26D005DD-813D-4DEB-A7D8-11B8723E595E";
constexpr UINT_PTR AudioTimer = 1;
constexpr UINT_PTR ShutdownTimer = 3;
constexpr UINT MergeIntervalMs = 250;
constexpr size_t LogLimit = 32;

void migrateStartup()
{
    HKEY run{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            0, KEY_QUERY_VALUE | KEY_SET_VALUE, &run) != ERROR_SUCCESS) return;
    constexpr wchar_t current[] = L"personalAPO";
    constexpr wchar_t previous[] = L"personalAPO Manager";
    const bool enabled = RegQueryValueExW(run, current, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS ||
        RegQueryValueExW(run, previous, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    if (enabled)
    {
        wchar_t executable[32768]{};
        const auto size = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
        if (size && size < ARRAYSIZE(executable))
        {
            const auto command = L"\"" + std::wstring(executable, size) + L"\" --background";
            if (RegSetValueExW(run, current, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                    static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS)
                RegDeleteValueW(run, previous);
        }
    }
    RegCloseKey(run);
}
}

bool Manager::start(HINSTANCE instance)
{
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = WindowClass;
    if (!RegisterClassW(&windowClass)) return false;
    // Explorer's TaskbarCreated broadcast reaches hidden top-level windows.
    if (!CreateWindowExW(0, WindowClass, AppName, WS_OVERLAPPED, 0, 0, 0, 0,
            nullptr, nullptr, instance, this))
        return false;

    if (!tray_.addTrayIcon(window_))
    {
        DestroyWindow(window_);
        return false;
    }
    if (!settings_.load(targets_)) log(L"적용 대상 설정을 읽을 수 없어 편집을 중지했습니다.");
    autoEnabled_ = settings_.autoEnabled();
    if (auto error = notifications_.start(window_); !error.empty()) log(std::move(error));
    refreshStatus(L"초기 상태 확인");

    return true;
}

int Manager::run(HINSTANCE instance, HANDLE ready, bool showEditor)
{
    if (!start(instance)) return 1;
    migrateStartup();
    SetEvent(ready);
    if (showEditor) openUi({});
    MSG message{};
    BOOL result{};
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (window_) DestroyWindow(window_);
    return result == -1 ? 1 : 0;
}

LRESULT CALLBACK Manager::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* manager = reinterpret_cast<Manager*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* data = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        manager = static_cast<Manager*>(data->lpCreateParams);
        manager->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(manager));
    }
    if (!manager) return DefWindowProcW(window, message, wParam, lParam);
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        manager->window_ = nullptr;
        return DefWindowProcW(window, message, wParam, lParam);
    }
    return manager->handleMessage(message, wParam, lParam);
}

LRESULT Manager::handleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    if (taskbarCreated_ && message == taskbarCreated_)
    {
        if (!tray_.addTrayIcon(window_)) log(L"Explorer 재시작 후 트레이 아이콘 추가 실패");
        return 0;
    }
    static const UINT uiMessage = RegisterWindowMessageW(manager::UiMessageName);
    if (uiMessage && message == uiMessage && lParam == 0)
    {
        if (wParam == manager::OpenEditor)
        {
            if (!closing_) openUi({});
            return 1;
        }
        if (wParam == manager::EditorReady)
        {
            if (closing_)
                if (const auto editor = editor_.editorWindow()) editor_.notifyEditor(window_, editor, L"--quit");
            return 1;
        }
        if (wParam == manager::EditorClosed && closing_)
        {
            DestroyWindow(window_);
            return 1;
        }
        if (wParam == manager::RefreshStatus)
        {
            refreshStatus(L"UI 상태 새로 고침");
            return manager::Refreshed;
        }
        if (!settings_.loaded()) return manager::Unavailable;
        if (wParam == manager::ApprovalMode || wParam == manager::DisableMode)
        {
            const bool enabled = wParam == manager::ApprovalMode;
            const auto directory = authorization::bin();
            if (enabled && (directory.empty() || !authorization::protectedObject(directory / L"PersonalApoRecovery.exe")))
                return manager::Unavailable;
            if (enabled != autoEnabled_)
            {
                if (!settings_.save(targets_, enabled)) return manager::Unavailable;
                autoEnabled_ = enabled;
                refreshStatus(enabled ? L"승인 후 자동 복구 활성화" : L"자동 복구 비활성화");
            }
        }
        else if (wParam != manager::ReadMode) return manager::Unavailable;
        const auto directory = autoEnabled_ ? authorization::bin() : std::filesystem::path{};
        return !directory.empty() && authorization::protectedObject(directory / L"PersonalApoRecovery.exe") ?
            manager::ModeApproval : manager::ModeOff;
    }
    switch (message)
    {
    case ApprovalMessage:
        offerApproval();
        return 0;
    case RecoveryFinishedMessage:
        finishRepair();
        return 0;
    case WM_COPYDATA:
    {
        const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
        if (data && data->dwData == MigrationMessage) return handleMigration(reinterpret_cast<HWND>(wParam), *data);
        return recordIntent(reinterpret_cast<HWND>(wParam), data);
    }
    case WM_POWERBROADCAST:
        if (wParam != PBT_APMRESUMEAUTOMATIC && wParam != PBT_APMRESUMESUSPEND)
            return DefWindowProcW(window_, message, wParam, lParam);
        identities_.clear();
        [[fallthrough]];
    case RegistryWatcher::message:
        registryDirty_ = true;
        queueAudioRefresh();
        return TRUE;
    case manager::DeviceNotifications::message:
        if (notifications_.active()) queueAudioRefresh();
        return 0;
    case WM_TIMER:
        if (wParam == ShutdownTimer)
        {
            KillTimer(window_, ShutdownTimer);
            if (!editor_.editorWindow() && editor_.status() == WAIT_OBJECT_0)
            {
                DestroyWindow(window_);
                return 0;
            }
            closing_ = false;
            MessageBoxW(window_, L"편집기가 아직 종료되지 않았습니다. 편집기를 닫고 다시 시도하십시오.",
                AppName, MB_OK | MB_ICONWARNING);
        }
        else if (wParam == AudioTimer)
        {
            if (!refreshQueued_) return 0;
            KillTimer(window_, AudioTimer);
            refreshQueued_ = false;
            processChanges();
        }
        else if (wParam == MigrationTimer)
        {
            KillTimer(window_, MigrationTimer);
            migration_.reset();
            refreshStatus({});
        }
        else if (wParam == RetryTimer)
        {
            KillTimer(window_, RetryTimer);
            refreshStatus({});
        }
        else if (wParam == RecoveryTimer)
        {
            KillTimer(window_, RecoveryTimer);
            refreshStatus({});
        }
        return 0;
    case manager::Tray::message:
        switch (LOWORD(lParam))
        {
        case WM_CONTEXTMENU:
        case WM_RBUTTONUP:
            showMenu({static_cast<short>(LOWORD(wParam)), static_cast<short>(HIWORD(wParam))});
            break;
        case NIN_SELECT:
        case NIN_KEYSELECT:
        case WM_LBUTTONDBLCLK:
            openUi({});
            break;
        }
        return 0;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION:
        if (wParam) DestroyWindow(window_);
        return 0;
    case WM_MEASUREITEM:
        if (lParam && tray_.measureMenu(*reinterpret_cast<MEASUREITEMSTRUCT*>(lParam))) return TRUE;
        return DefWindowProcW(window_, message, wParam, lParam);
    case WM_DRAWITEM:
        if (lParam && tray_.paintMenu(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam))) return TRUE;
        return DefWindowProcW(window_, message, wParam, lParam);
    case WM_CLOSE:
        closeApplication();
        return 0;
    case WM_DESTROY:
        closeRecoveryHandles();
        KillTimer(window_, AudioTimer);
        KillTimer(window_, RecoveryTimer);
        KillTimer(window_, RetryTimer);
        registry_.stop();
        notifications_.stop();
        editor_.reset();
        tray_.remove(window_);
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window_, message, wParam, lParam);
    }
}

void Manager::openUi(const std::wstring& request)
{
    if (!closing_) editor_.open(window_, request);
}

void Manager::showMenu(POINT point)
{
    if (closing_) return;
    const auto command = tray_.show(window_, point, latest_, recoveryProcess_ != nullptr);
    if (!window_) return;
    switch (command)
    {
    case manager::TrayCommand::open: openUi({}); break;
    case manager::TrayCommand::settings: openUi(L"--settings"); break;
    case manager::TrayCommand::recovery: showRecoveryMenu(point); break;
    case manager::TrayCommand::quit: PostMessageW(window_, WM_CLOSE, 0, 0); break;
    case manager::TrayCommand::none: break;
    }
}

void Manager::closeApplication()
{
    if (closing_) return;
    if (const auto editor = editor_.editorWindow())
    {
        closing_ = true;
        if (editor_.notifyEditor(window_, editor, L"--quit") && SetTimer(window_, ShutdownTimer, 8000, nullptr)) return;
        closing_ = false;
        MessageBoxW(window_, L"편집기 종료 요청을 완료하지 못했습니다.", AppName, MB_OK | MB_ICONWARNING);
        return;
    }
    if (editor_.status() == WAIT_TIMEOUT)
    {
        if (SetTimer(window_, ShutdownTimer, 8000, nullptr))
        {
            closing_ = true;
            return;
        }
    }
    DestroyWindow(window_);
}

void Manager::queueAudioRefresh()
{
    if (refreshQueued_) return;
    refreshQueued_ = SetTimer(window_, AudioTimer, MergeIntervalMs, nullptr) != 0;
    if (!refreshQueued_) processChanges();
}

void Manager::processChanges()
{
    const auto changed = notifications_.takeChanges();
    if (changed) identities_.clear();
    if (std::exchange(registryDirty_, false) || changed) refreshStatus({});
}

void Manager::refreshStatus(std::wstring reason)
{
    std::set<std::wstring> keys{L"SOFTWARE\\EqualizerAPO"};
    for (unsigned index : {0U, 1U})
    {
        const auto guid = apoSlotGuid(index);
        keys.insert(L"SOFTWARE\\Classes\\CLSID\\" + guid + L"\\InprocServer32");
        keys.insert(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\" + guid);
    }
    for (const auto& target : targets_)
    {
        GUID verified{};
        if (!target.selected() || target.identity.guid.size() != 38 || FAILED(IIDFromString(target.identity.guid.c_str(), &verified))) continue;
        keys.insert(std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\") +
            (target.direction == Direction::input ? L"Capture\\" : L"Render\\") + target.identity.guid + L"\\FxProperties");
        keys.insert(L"SOFTWARE\\EqualizerAPO\\Child APOs\\" + target.identity.guid);
    }
    const bool complete = registry_.update(window_, keys);
    if (!complete && registryComplete_) log(L"Registry change notification unavailable");
    registryComplete_ = complete;
    auto snapshot = manager::readAudioStatus(notifications_.enumerator());
    status_ = manager::formatAudioStatus(snapshot);
    updateRecovery(snapshot);
    if (!notifications_.active()) status_ += L"\n장치 알림 미수신 상태. 메뉴에서 새로 고침할 수 있습니다.";
    if (!reason.empty()) log(std::move(reason));

    const auto update = [&](manager::DeviceTracker& tracker, const manager::EndpointList& endpoints, const wchar_t* direction)
    {
        constexpr size_t DetailLimit = 8;
        const auto changes = tracker.update(endpoints);
        size_t index = 0;
        for (const auto& change : changes)
        {
            if (index++ == DetailLimit)
            {
                log(std::wstring(direction) + L" 추가 변경 " + std::to_wstring(changes.size() - DetailLimit) + L"건 생략");
                break;
            }
            using manager::ChangeKind;
            std::wstring description;
            switch (change.kind)
            {
            case ChangeKind::added: description = L"신규 활성 장치"; break;
            case ChangeKind::reactivated: description = L"재연결 또는 재활성화"; break;
            case ChangeKind::removed: description = manager::describeRemoval(notifications_.enumerator(), change.id); break;
            case ChangeKind::updated: description = L"장치 이름 또는 APO 슬롯 상태 변경"; break;
            case ChangeKind::defaultChanged: description = change.id.empty() ? L"기본 장치 없음으로 변경" : L"기본 장치 변경"; break;
            }
            log(std::wstring(direction) + L" " + description + (change.name.empty() ? L"" : L": " + change.name));
        }
    };
    update(outputTracker_, snapshot.outputs, L"출력");
    update(inputTracker_, snapshot.inputs, L"입력");

    if (!registrationAndConfig_.empty() && registrationAndConfig_ != snapshot.registrationAndConfig)
        log(L"APO 등록 키 또는 설정 경로 확인 결과 변경");
    registrationAndConfig_ = std::move(snapshot.registrationAndConfig);
    if (lastDiagnostics_ != snapshot.diagnostics)
    {
        for (const auto& diagnostic : snapshot.diagnostics) log(diagnostic);
        lastDiagnostics_ = std::move(snapshot.diagnostics);
    }
    latest_ = std::move(snapshot);
    publishStatus();
}

void Manager::log(std::wstring text)
{
    if (log_.size() == LogLimit) log_.pop_front();
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t time[12]{};
    swprintf_s(time, L"%02u:%02u:%02u ", static_cast<unsigned>(now.wHour),
        static_cast<unsigned>(now.wMinute), static_cast<unsigned>(now.wSecond));
    log_.push_back(time + text);
}

void Manager::publishStatus()
{
    uiSnapshot_.publish(latest_, targets_, status_, log_, migration_ ? &*migration_ : nullptr);
}
}

using namespace manager;

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int)
{
    const bool showEditor = std::wstring(arguments) != L"--background";
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, manager::ReadyEvent);
    if (!ready) return 1;
    HANDLE mutex = CreateMutexW(nullptr, FALSE, MutexName);
    const DWORD mutexResult = GetLastError();
    if (!mutex)
    {
        CloseHandle(ready);
        return 1;
    }
    if (mutexResult == ERROR_ALREADY_EXISTS)
    {
        if (showEditor)
        {
            if (!FindWindowW(WindowClass, nullptr) && WaitForSingleObject(ready, 2000) != WAIT_OBJECT_0)
            {
                CloseHandle(mutex);
                CloseHandle(ready);
                return 1;
            }
            if (const auto window = FindWindowW(WindowClass, nullptr))
            {
                DWORD pid{};
                GetWindowThreadProcessId(window, &pid);
                if (pid) AllowSetForegroundWindow(pid);
                PostMessageW(window, RegisterWindowMessageW(manager::UiMessageName), manager::OpenEditor, 0);
            }
        }
        CloseHandle(mutex);
        CloseHandle(ready);
        return 0;
    }
    ResetEvent(ready);

    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    int result = 1;
    if (SUCCEEDED(initialized))
    {
        {
            Manager manager;
            result = manager.run(instance, ready, showEditor);
        }
        CoUninitialize();
    }
    ResetEvent(ready);
    CloseHandle(ready);
    CloseHandle(mutex);
    if (result != 0) MessageBoxW(nullptr, L"Manager를 시작하거나 메시지를 처리하지 못했습니다.", AppName, MB_OK | MB_ICONERROR);
    return result;
}
