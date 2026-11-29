#include "AudioStatus.h"
#include "TargetSettings.h"

#include <objbase.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <deque>
#include <iterator>
#include <new>
#include <utility>

namespace
{
using Microsoft::WRL::ComPtr;
constexpr wchar_t AppName[] = L"personalAPO Manager";
constexpr wchar_t WindowClass[] = L"personalAPO.Manager.Window";
constexpr wchar_t MutexName[] = L"Local\\personalAPO.Manager.26D005DD-813D-4DEB-A7D8-11B8723E595E";
constexpr UINT AudioMessage = WM_APP + 1;
constexpr UINT TrayMessage = WM_APP + 2;
constexpr UINT TrayId = 1;
constexpr UINT_PTR AudioTimer = 1;
constexpr UINT_PTR RecoveryTimer = 2;
constexpr UINT FirstTargetCommand = 100;
constexpr UINT MergeIntervalMs = 250;
constexpr size_t LogLimit = 32;

enum Change : unsigned { Added = 1, Removed = 2, State = 4, Default = 8, Property = 16 };
enum Menu : UINT { ShowStatus = 1, Refresh, ShowLog, Quit };

class Notifications final : public IMMNotificationClient
{
public:
    explicit Notifications(HWND window) : window_(window) {}

    void detach() { window_.store(nullptr); }
    unsigned takeChanges() { return pending_.exchange(0); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override
    {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(IMMNotificationClient)) return E_NOINTERFACE;
        *result = static_cast<IMMNotificationClient*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG count = --references_;
        if (count == 0) delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return queue(Added); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return queue(Removed); }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return queue(State); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
    {
        return (flow == eRender || flow == eCapture) && role == eMultimedia ? queue(Default) : S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return queue(Property); }

private:
    HRESULT queue(unsigned change)
    {
        const HWND window = window_.load();
        if (window && pending_.fetch_or(change) == 0 && !PostMessageW(window, AudioMessage, 0, 0))
            pending_.exchange(0);
        return S_OK;
    }

    std::atomic<ULONG> references_{1};
    std::atomic<HWND> window_;
    std::atomic<unsigned> pending_{0};
};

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

struct TargetAssessment
{
    manager::Target target;
    manager::RecoveryCheck check;
    std::optional<manager::Decision> shown;
};

class Manager
{
public:
    int run(HINSTANCE instance)
    {
        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = windowProc;
        windowClass.hInstance = instance;
        windowClass.lpszClassName = WindowClass;
        if (!RegisterClassW(&windowClass)) return 1;
        // Explorer's TaskbarCreated broadcast reaches hidden top-level windows.
        if (!CreateWindowExW(0, WindowClass, AppName, WS_OVERLAPPED, 0, 0, 0, 0,
                nullptr, nullptr, instance, this))
            return 1;

        if (!addTrayIcon())
        {
            DestroyWindow(window_);
            return 1;
        }
        if (!settings_.load(targets_)) log(L"적용 대상 설정을 읽을 수 없어 편집을 중지했습니다.");
        startNotifications();
        refreshStatus(L"초기 상태 확인");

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

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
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

    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (taskbarCreated_ && message == taskbarCreated_)
        {
            if (!addTrayIcon()) log(L"Explorer 재시작 후 트레이 아이콘 추가 실패");
            return 0;
        }
        switch (message)
        {
        case AudioMessage:
            if (notifications_ && !SetTimer(window_, AudioTimer, MergeIntervalMs, nullptr)) processChanges();
            return 0;
        case WM_TIMER:
            if (wParam == AudioTimer)
            {
                KillTimer(window_, AudioTimer);
                processChanges();
            }
            else if (wParam == RecoveryTimer)
            {
                KillTimer(window_, RecoveryTimer);
                refreshStatus({});
            }
            return 0;
        case TrayMessage:
            switch (LOWORD(lParam))
            {
            case WM_CONTEXTMENU:
            case WM_RBUTTONUP:
                showMenu();
                break;
            case NIN_SELECT:
            case NIN_KEYSELECT:
            case WM_LBUTTONDBLCLK:
                showStatus();
                break;
            }
            return 0;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION:
            if (wParam) DestroyWindow(window_);
            return 0;
        case WM_CLOSE:
            DestroyWindow(window_);
            return 0;
        case WM_DESTROY:
            stopNotifications();
            {
                auto icon = trayData();
                Shell_NotifyIconW(NIM_DELETE, &icon);
            }
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window_, message, wParam, lParam);
        }
    }

    NOTIFYICONDATAW trayData() const
    {
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = window_;
        data.uID = TrayId;
        return data;
    }

    bool addTrayIcon()
    {
        auto icon = trayData();
        icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
        icon.uCallbackMessage = TrayMessage;
        icon.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wcscpy_s(icon.szTip, AppName);
        if (!Shell_NotifyIconW(NIM_ADD, &icon)) return false;
        icon.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &icon);
        return true;
    }

    void showStatus() const
    {
        const auto text = status_;
        MessageBoxW(window_, text.c_str(), AppName, MB_OK | MB_ICONINFORMATION);
    }

    void showMenu()
    {
        const HMENU menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, ShowStatus, L"장치 및 APO 상태");
        AppendMenuW(menu, MF_STRING, Refresh, L"상태 새로 고침");
        AppendMenuW(menu, MF_STRING, ShowLog, L"최근 이벤트");
        const auto choices = appendTargetMenu(menu);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, Quit, L"종료");
        POINT point{};
        GetCursorPos(&point);
        SetForegroundWindow(window_);
        const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
            point.x, point.y, 0, window_, nullptr);
        DestroyMenu(menu);
        if (!window_) return;
        PostMessageW(window_, WM_NULL, 0, 0);

        if (command == ShowStatus) showStatus();
        else if (command == Refresh)
        {
            if (!notifications_) startNotifications();
            refreshStatus(L"수동 상태 확인");
            showStatus();
        }
        else if (command == ShowLog)
        {
            std::wstring text;
            for (const auto& line : log_) text += line + L"\n";
            MessageBoxW(window_, text.c_str(), L"personalAPO Manager - 최근 이벤트", MB_OK);
        }
        else if (command == Quit) PostMessageW(window_, WM_CLOSE, 0, 0);
        else if (command >= FirstTargetCommand && command - FirstTargetCommand < choices.size())
            toggleTarget(choices[command - FirstTargetCommand]);
    }

    std::vector<manager::Target> appendTargetMenu(HMENU menu) const
    {
        using namespace manager;
        std::vector<Target> choices;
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
                add({direction, device.id}, device.name.empty() ? L"이름 미확인" : device.name);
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

    void toggleTarget(const manager::Target& target)
    {
        auto next = targets_;
        const auto existing = std::find(next.begin(), next.end(), target);
        const bool enabling = existing == next.end();
        if (enabling) next.push_back(target);
        else next.erase(existing);
        if (next.size() > manager::TargetLimit || !settings_.save(next))
        {
            log(L"적용 대상 저장 실패 또는 대상 수 제한 초과");
            MessageBoxW(window_, L"적용 대상을 저장하지 못했습니다. 최근 이벤트와 설정 파일을 확인하십시오.",
                AppName, MB_OK | MB_ICONWARNING);
            return;
        }
        targets_ = std::move(next);
        refreshStatus(enabling ? L"APO 적용 의도 저장" : L"APO 적용 의도 해제");
    }

    void startNotifications()
    {
        enumerator_.Reset();
        auto result = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(enumerator_.GetAddressOf()));
        if (FAILED(result)) { log(L"Core Audio 열기 실패 (HRESULT " + std::to_wstring(result) + L")"); return; }

        auto* callback = new (std::nothrow) Notifications(window_);
        if (!callback) { log(L"장치 알림 초기화에 필요한 메모리 할당 실패"); return; }
        notifications_.Attach(callback);
        result = enumerator_->RegisterEndpointNotificationCallback(callback);
        if (FAILED(result))
        {
            callback->detach();
            notifications_.Reset();
            log(L"장치 알림 등록 실패 (HRESULT " + std::to_wstring(result) + L")");
        }
    }

    void stopNotifications()
    {
        KillTimer(window_, AudioTimer);
        KillTimer(window_, RecoveryTimer);
        if (notifications_)
        {
            notifications_.Get()->detach();
            enumerator_->UnregisterEndpointNotificationCallback(notifications_.Get());
            notifications_.Reset();
        }
        enumerator_.Reset();
    }

    void processChanges()
    {
        if (!notifications_) return;
        const unsigned changes = notifications_.Get()->takeChanges();
        if (!changes) return;
        refreshStatus({});
    }

    void refreshStatus(std::wstring reason)
    {
        auto snapshot = manager::readAudioStatus(enumerator_.Get());
        status_ = manager::formatAudioStatus(snapshot);
        updateRecovery(snapshot);
        if (!notifications_) status_ += L"\n장치 알림 미수신 상태. 메뉴에서 새로 고침할 수 있습니다.";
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
                case ChangeKind::removed: description = manager::describeRemoval(enumerator_.Get(), change.id); break;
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
    }

    void updateRecovery(const manager::AudioStatus& snapshot)
    {
        using namespace manager;
        assessments_.erase(std::remove_if(assessments_.begin(), assessments_.end(), [&](const auto& entry) {
            return std::find(targets_.begin(), targets_.end(), entry.target) == targets_.end();
        }), assessments_.end());

        status_ += L"\n\nAPO 적용 대상 · Dry-run";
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
                assessments_.push_back({target, {}, {}});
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

            const auto delay = assessment->check.remainingMs(now);
            if (delay && (!nextDelay || delay < nextDelay)) nextDelay = delay;
        }
        if (!targets_.empty()) status_ += L"\n  목록에 없는 장치는 판단 제외";
        KillTimer(window_, RecoveryTimer);
        if (nextDelay && !SetTimer(window_, RecoveryTimer, nextDelay, nullptr))
            log(L"Dry-run 재확인 타이머를 설정하지 못했습니다.");
    }

    void log(std::wstring text)
    {
        if (log_.size() == LogLimit) log_.pop_front();
        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t time[12]{};
        swprintf_s(time, L"%02u:%02u:%02u ", static_cast<unsigned>(now.wHour),
            static_cast<unsigned>(now.wMinute), static_cast<unsigned>(now.wSecond));
        log_.push_back(time + text);
    }

    HWND window_{};
    UINT taskbarCreated_{};
    ComPtr<IMMDeviceEnumerator> enumerator_;
    ComPtr<Notifications> notifications_;
    std::wstring status_ = L"아직 상태를 확인하지 않았습니다.";
    manager::DeviceTracker outputTracker_;
    manager::DeviceTracker inputTracker_;
    std::wstring registrationAndConfig_;
    std::vector<std::wstring> lastDiagnostics_;
    std::deque<std::wstring> log_;
    manager::TargetSettings settings_;
    std::vector<manager::Target> targets_;
    std::vector<TargetAssessment> assessments_;
    manager::AudioStatus latest_;
};
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    HANDLE mutex = CreateMutexW(nullptr, FALSE, MutexName);
    const DWORD mutexResult = GetLastError();
    if (!mutex) return 1;
    if (mutexResult == ERROR_ALREADY_EXISTS)
    {
        CloseHandle(mutex);
        return 0;
    }

    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    int result = 1;
    if (SUCCEEDED(initialized))
    {
        {
            Manager manager;
            result = manager.run(instance);
        }
        CoUninitialize();
    }
    CloseHandle(mutex);
    if (result != 0) MessageBoxW(nullptr, L"Manager를 시작하거나 메시지를 처리하지 못했습니다.", AppName, MB_OK | MB_ICONERROR);
    return result;
}
