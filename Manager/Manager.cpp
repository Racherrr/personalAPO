#include "AudioStatus.h"
#include "UiSnapshot.h"
#include "UiMessage.h"
#include "AutoRecovery.h"
#include "TargetSettings.h"
#include "RecoveryIdentity.h"
#include "SlotRepair.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shellscalingapi.h>
#include <knownfolders.h>
#include <unordered_map>
#include <filesystem>
#include <fstream>
#include <array>
#include <sstream>
#include <unordered_set>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <deque>
#include <iterator>
#include <memory>
#include <new>
#include <utility>

namespace
{
using Microsoft::WRL::ComPtr;
constexpr wchar_t AppName[] = L"personalAPO Manager";
constexpr auto WindowClass = manager::ManagerWindowClass;
constexpr wchar_t MutexName[] = L"Local\\personalAPO.Manager.26D005DD-813D-4DEB-A7D8-11B8723E595E";
constexpr UINT AudioMessage = WM_APP + 1;
constexpr UINT TrayMessage = WM_APP + 2;
constexpr UINT RecoveryFinishedMessage = WM_APP + 3;
constexpr UINT TrayId = 1;
constexpr UINT_PTR AudioTimer = 1;
constexpr UINT_PTR RecoveryTimer = 2;
constexpr UINT_PTR ShutdownTimer = 3;
constexpr UINT FirstTargetCommand = 100;
constexpr UINT FirstRecoveryCommand = 10000;
constexpr UINT MergeIntervalMs = 250;
constexpr size_t LogLimit = 32;

enum Change : unsigned { Added = 1, Removed = 2, State = 4, Default = 8, Property = 16 };
enum Menu : UINT { Quit = 1, ManualRecovery, OpenUi, OpenSettings };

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

    bool start(HINSTANCE instance)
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

        if (!addTrayIcon())
        {
            DestroyWindow(window_);
            return false;
        }
        if (!settings_.load(targets_)) log(L"적용 대상 설정을 읽을 수 없어 편집을 중지했습니다.");
        autoEnabled_ = settings_.autoEnabled();
        startNotifications();
        refreshStatus(L"초기 상태 확인");

        return true;
    }

    void stop()
    {
        if (window_) DestroyWindow(window_);
    }

    manager::UiReply request(manager::UiRequest value)
    {
        return window_ ? static_cast<manager::UiReply>(handleMessage(
            RegisterWindowMessageW(manager::UiMessageName), value, 0)) : manager::Unavailable;
    }

    int run(HINSTANCE instance, HANDLE ready, bool showEditor)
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
                    if (const auto editor = editorWindow()) notifyEditor(editor, L"--quit");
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
            if (wParam == manager::EnableDryRun || wParam == manager::DisableDryRun)
            {
                const bool enabled = wParam == manager::EnableDryRun;
                if (enabled != autoEnabled_)
                {
                    if (!settings_.save(targets_, enabled)) return manager::Unavailable;
                    autoEnabled_ = enabled;
                    refreshStatus(enabled ? L"자동 복구 Dry-run 활성화" : L"자동 복구 Dry-run 비활성화");
                }
            }
            else if (wParam != manager::ReadDryRun) return manager::Unavailable;
            return autoEnabled_ ? manager::DryRunOn : manager::DryRunOff;
        }
        switch (message)
        {
        case RecoveryFinishedMessage:
            finishRepair();
            return 0;
        case AudioMessage:
            if (notifications_ && !SetTimer(window_, AudioTimer, MergeIntervalMs, nullptr)) processChanges();
            return 0;
        case WM_TIMER:
            if (wParam == ShutdownTimer)
            {
                KillTimer(window_, ShutdownTimer);
                if (!editorWindow() && (!editorProcess_ || WaitForSingleObject(editorProcess_, 0) == WAIT_OBJECT_0))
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
            if (visibleMenu_ && lParam)
            {
                auto* measure = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
                if (measure->CtlType == ODT_MENU && measure->itemData < visibleMenu_->labels.size())
                {
                    measure->itemHeight = MulDiv(34, visibleMenu_->dpi, 96);
                    measure->itemWidth = MulDiv(340, visibleMenu_->dpi, 96);
                    return TRUE;
                }
            }
            return DefWindowProcW(window_, message, wParam, lParam);
        case WM_DRAWITEM:
            if (lParam && paintMenu(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam))) return TRUE;
            return DefWindowProcW(window_, message, wParam, lParam);
        case WM_CLOSE:
            closeApplication();
            return 0;
        case WM_DESTROY:
            stopNotifications();
            if (editorProcess_) CloseHandle(std::exchange(editorProcess_, nullptr));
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
        icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
        if (!icon.hIcon) icon.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wcscpy_s(icon.szTip, AppName);
        if (!Shell_NotifyIconW(NIM_ADD, &icon)) return false;
        icon.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &icon);
        return true;
    }

    std::optional<std::unordered_set<std::string>> configuredEq() const
    {
        // Read only when the menu opens. External or malformed configurations
        // cannot establish personalAPO's per-device EQ state.
        if (latest_.configFile.empty()) return std::nullopt;
        std::ifstream file(std::filesystem::path(latest_.configFile), std::ios::binary);
        if (!file) return std::nullopt;
        std::string bytes(1024 * 1024 + 1, '\0');
        file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!file.eof() || file.bad()) return std::nullopt;
        bytes.resize(static_cast<size_t>(file.gcount()));
        if (bytes.find('\0') != std::string::npos) return std::nullopt;
        if (bytes.compare(0, 3, "\xef\xbb\xbf") == 0) bytes.erase(0, 3);

        constexpr char begin[] = "# begin personalapo ";
        constexpr char end[] = "# end personalapo ";
        std::unordered_set<std::string> enabled;
        std::istringstream lines(std::move(bytes));
        std::string line, guid;
        bool managed = false;
        bool expectDevice = false;
        while (std::getline(lines, line))
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            for (auto& ch : line)
                if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            if (expectDevice)
            {
                if (line != "device: " + guid) return std::nullopt;
                expectDevice = false;
            }
            else if (line.compare(0, sizeof(begin) - 1, begin) == 0)
            {
                if (!managed || !guid.empty()) return std::nullopt;
                guid = line.substr(sizeof(begin) - 1);
                if (guid.size() != 38 || guid.front() != '{' || guid.back() != '}' ||
                    !enabled.insert(guid).second) return std::nullopt;
                expectDevice = true;
            }
            else if (line.compare(0, sizeof(end) - 1, end) == 0)
            {
                if (guid.empty() || line != end + guid) return std::nullopt;
                guid.clear();
            }
            else if (line == "# personalapo managed blocks v1")
            {
                if (managed || !guid.empty()) return std::nullopt;
                managed = true;
            }
            else
            {
                const auto start = line.find_first_not_of(" \t");
                if (start == std::string::npos) continue;
                if (line[start] == '#')
                {
                    if (line.compare(start, sizeof(begin) - 2, "# begin personalapo") == 0 ||
                        line.compare(start, sizeof(end) - 2, "# end personalapo") == 0) return std::nullopt;
                    continue;
                }
                if (guid.empty()) return std::nullopt;
                const auto colon = line.find(':', start);
                const auto command = line.substr(start, colon - start);
                if (colon == std::string::npos || line.find_first_not_of(" \t", colon + 1) == std::string::npos || (command != "preamp" && command != "filter" &&
                    command != "graphiceq" && command != "channel" && command != "copy" &&
                    command != "delay" && command != "convolution" && command != "vstplugin"))
                    return std::nullopt;
            }
        }
        if (!guid.empty() || !managed) return std::nullopt;
        return enabled;
    }

    static std::unordered_map<std::wstring, std::wstring> readAliases()
    {
        PWSTR raw{};
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &raw))) return {};
        const std::filesystem::path path = std::filesystem::path(raw) / L"personalAPO" / L"device-aliases.txt";
        CoTaskMemFree(raw);
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const auto size = file.tellg();
        if (size <= 0 || size > 1024 * 1024 || static_cast<std::streamoff>(size) % sizeof(wchar_t)) return {};
        std::wstring text(static_cast<size_t>(size) / sizeof(wchar_t), L'\0');
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(text.data()), static_cast<std::streamsize>(size))) return {};
        std::unordered_map<std::wstring, std::wstring> aliases;
        std::wistringstream lines(text);
        std::wstring line;
        while (std::getline(lines, line))
        {
            const auto tab = line.find(L'\t');
            if (tab != std::wstring::npos && tab + 1 < line.size())
                aliases.emplace(line.substr(0, tab), line.substr(tab + 1));
        }
        return aliases;
    }

    struct MenuRows
    {
        std::array<std::wstring, 7> labels;
        bool dark{};
        UINT dpi{96};
        HFONT iconFont{};
    };
    MenuRows* visibleMenu_{};

    bool paintMenu(const DRAWITEMSTRUCT& item) const
    {
        if (!visibleMenu_ || item.CtlType != ODT_MENU || item.itemData >= visibleMenu_->labels.size()) return false;
        const auto& rows = *visibleMenu_;
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const COLORREF surface = rows.dark ? RGB(49,51,56) : RGB(247,245,239);
        const COLORREF hover = rows.dark ? RGB(70,77,81) : RGB(229,239,223);
        const COLORREF ink = rows.dark ? RGB(219,222,225) : RGB(37,37,37);
        const COLORREF accent = rows.dark ? RGB(166,212,184) : RGB(61,116,55);
        const auto dc = item.hDC;
        const auto saved = SaveDC(dc);
        SetDCBrushColor(dc, selected ? hover : surface);
        FillRect(dc, &item.rcItem, reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        RECT text = item.rcItem;
        const int pad = MulDiv(12, rows.dpi, 96);
        text.left += pad;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, accent);
        static constexpr const wchar_t* icons[]{L"\uE8A7", L"\uE767", L"\uE720", L"", L"\uE777", L"\uE713", L"\uE8BB"};
        const auto originalFont = GetCurrentObject(dc, OBJ_FONT);
        if (rows.iconFont) SelectObject(dc, rows.iconFont);
        DrawTextW(dc, icons[item.itemData], -1, &text, DT_SINGLELINE | DT_VCENTER);
        SelectObject(dc, originalFont);
        text.left += pad * 2;
        text.right -= pad;
        const auto& label = rows.labels[item.itemData];
        const auto suffix = label.rfind(L" · EQ ");
        auto length = static_cast<int>(label.size());
        if ((item.itemData == 1 || item.itemData == 2) && suffix != std::wstring::npos)
        {
            const auto state = label.substr(suffix + 3);
            SIZE extent{};
            GetTextExtentPoint32W(dc, state.c_str(), static_cast<int>(state.size()), &extent);
            SetTextColor(dc, state == L"EQ 켜짐" ? accent : ink);
            DrawTextW(dc, state.c_str(), -1, &text, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
            text.right -= extent.cx + pad;
            length = static_cast<int>(suffix);
        }
        SetTextColor(dc, ink);
        DrawTextW(dc, label.c_str(), length, &text,
            DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_HIDEPREFIX);
        RestoreDC(dc, saved);
        return true;
    }

    void showMenu(POINT point)
    {
        if (closing_ || visibleMenu_) return;
        const HMENU menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, OpenUi, L"메인 설정창 열기");
        const auto eq = configuredEq();
        const auto aliases = readAliases();
        const auto appendDefault = [&](const wchar_t* label, const wchar_t* prefix, const manager::EndpointList& endpoints) {
            std::wstring caption = label;
            if (!endpoints.defaultId) caption += L" · 조회 실패";
            else if (endpoints.defaultId->empty()) caption += L" · 미연결";
            else
            {
                const auto device = std::find_if(endpoints.active.begin(), endpoints.active.end(),
                    [&](const auto& entry) { return entry.id == *endpoints.defaultId; });
                if (device == endpoints.active.end()) caption += L" · 장치 확인 대기";
                else
                {
                    std::wstring name = device->name.empty() ? L"이름 미확인" : device->name;
                    const auto alias = aliases.find(prefix + device->id);
                    if (alias != aliases.end()) name = alias->second;
                    if (name.size() > 40)
                    {
                        name.resize(40);
                        if (name.back() >= 0xD800 && name.back() <= 0xDBFF) name.pop_back();
                        name += L"…";
                    }
                    caption += L" · ";
                    for (const auto ch : name)
                    {
                        if (ch == L'&') caption += L'&';
                        caption += ch == L'\t' || ch == L'\n' || ch == L'\r' ? L' ' : ch;
                    }
                    std::string guid;
                    for (auto ch : device->guid)
                        guid += static_cast<char>(ch >= L'A' && ch <= L'F' ? ch + (L'a' - L'A') : ch);
                    caption += !eq || guid.empty() ? L" · EQ 미확인" :
                        eq->count(guid) ? L" · EQ 켜짐" : L" · EQ 꺼짐";
                }
            }
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, caption.c_str());
        };
        appendDefault(L"출력", L"O:", latest_.outputs);
        appendDefault(L"입력", L"I:", latest_.inputs);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (recoveryProcess_ ? MF_GRAYED : 0), ManualRecovery, L"수동 복구");
        AppendMenuW(menu, MF_STRING, OpenSettings, L"설정");
        AppendMenuW(menu, MF_STRING, Quit, L"종료");
        if (point.x == -1 && point.y == -1) GetCursorPos(&point);
        MenuRows rows;
        UINT dpiX{}, dpiY{};
        if (SUCCEEDED(GetDpiForMonitor(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpiX, &dpiY)))
            rows.dpi = dpiX;
        PWSTR local{};
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
        {
            std::ifstream pref(std::filesystem::path(local) / L"personalAPO" / L"tray-theme", std::ios::binary);
            rows.dark = pref.get() == 'D';
            CoTaskMemFree(local);
        }
        HIGHCONTRASTW contrast{sizeof(HIGHCONTRASTW)};
        if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
            !(contrast.dwFlags & HCF_HIGHCONTRASTON))
        {
            rows.iconFont = CreateFontW(-MulDiv(16, rows.dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH, L"Segoe MDL2 Assets");
            for (UINT i = 0; i < rows.labels.size(); ++i)
            {
                if (i == 3) continue;
                wchar_t label[256]{};
                GetMenuStringW(menu, i, label, ARRAYSIZE(label), MF_BYPOSITION);
                rows.labels[i] = label;
                MENUITEMINFOW info{sizeof(MENUITEMINFOW)};
                info.fMask = MIIM_FTYPE | MIIM_DATA;
                info.fType = MFT_OWNERDRAW;
                info.dwItemData = i;
                SetMenuItemInfoW(menu, i, TRUE, &info);
            }
        }
        visibleMenu_ = &rows;
        SetForegroundWindow(window_);
        const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
            point.x, point.y, 0, window_, nullptr);
        visibleMenu_ = nullptr;
        DestroyMenu(menu);
        if (rows.iconFont) DeleteObject(rows.iconFont);
        if (!window_) return;
        PostMessageW(window_, WM_NULL, 0, 0);

        if (command == OpenUi) openUi({});
        else if (command == OpenSettings) openUi(L"--settings");
        else if (command == ManualRecovery) showRecoveryMenu(point);
        else if (command == Quit) PostMessageW(window_, WM_CLOSE, 0, 0);
    }

    HWND editorWindow() const
    {
        HWND editor{};
        EnumWindows([](HWND candidate, LPARAM argument) -> BOOL {
            if (!GetPropW(candidate, manager::EditorWindowProperty)) return TRUE;
            *reinterpret_cast<HWND*>(argument) = candidate;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&editor));
        return editor;
    }

    bool notifyEditor(HWND editor, const std::wstring& request)
    {
        COPYDATASTRUCT command{};
        command.dwData = manager::EditorCommand;
        command.cbData = static_cast<DWORD>((request.size() + 1) * sizeof(wchar_t));
        command.lpData = const_cast<wchar_t*>(request.c_str());
        DWORD_PTR accepted{};
        return SendMessageTimeoutW(editor, WM_COPYDATA, reinterpret_cast<WPARAM>(window_),
            reinterpret_cast<LPARAM>(&command), SMTO_ABORTIFHUNG | SMTO_BLOCK, 700, &accepted) && accepted;
    }

    void closeApplication()
    {
        if (closing_) return;
        if (const auto editor = editorWindow())
        {
            closing_ = true;
            if (notifyEditor(editor, L"--quit") && SetTimer(window_, ShutdownTimer, 8000, nullptr)) return;
            closing_ = false;
            MessageBoxW(window_, L"편집기 종료 요청을 완료하지 못했습니다.", AppName, MB_OK | MB_ICONWARNING);
            return;
        }
        if (editorProcess_ && WaitForSingleObject(editorProcess_, 0) == WAIT_TIMEOUT)
        {
            if (SetTimer(window_, ShutdownTimer, 8000, nullptr))
            {
                closing_ = true;
                return;
            }
        }
        DestroyWindow(window_);
    }

    void openUi(const std::wstring& request)
    {
        if (closing_) return;
        if (const auto editor = editorWindow())
        {
            DWORD pid{};
            GetWindowThreadProcessId(editor, &pid);
            if (pid) AllowSetForegroundWindow(pid);
            notifyEditor(editor, request);
            return;
        }
        if (editorProcess_)
        {
            if (WaitForSingleObject(editorProcess_, 0) == WAIT_TIMEOUT) return;
            CloseHandle(std::exchange(editorProcess_, nullptr));
        }
        if (request.find_first_of(L"\"\\\r\n") != std::wstring::npos) return;
        wchar_t executable[32768]{};
        const auto length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
        if (!length || length >= ARRAYSIZE(executable)) return;
        const std::wstring module(executable, length);
        const auto directory = module.substr(0, module.find_last_of(L'\\') + 1);
        const auto path = directory + L"PersonalApoUI.exe";
        const auto args = request.empty() ? std::wstring(L"--managed") : L"--managed \"" + request + L"\"";
        SHELLEXECUTEINFOW launch{};
        launch.cbSize = sizeof(launch);
        launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        launch.hwnd = window_;
        launch.lpVerb = L"open";
        launch.lpFile = path.c_str();
        launch.lpParameters = args.c_str();
        launch.lpDirectory = directory.c_str();
        launch.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&launch))
            editorProcess_ = launch.hProcess;
        else
            MessageBoxW(window_, L"PersonalApoUI.exe를 열 수 없습니다. UI 빌드 대상과 Qt 런타임을 확인하십시오.",
                AppName, MB_OK | MB_ICONINFORMATION);
    }

    std::vector<manager::Target> appendTargetMenu(HMENU menu) const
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

    void toggleTarget(const manager::Target& target)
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

    void showRecoveryMenu(POINT point)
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

    void repairMessage(const wchar_t* message)
    {
        log(message);
        publishStatus();
        MessageBoxW(window_, message, AppName, MB_OK | MB_ICONINFORMATION);
    }

    void startRepair(const manager::Target& target)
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

    static void CALLBACK recoveryDone(void* context, BOOLEAN)
    {
        PostMessageW(static_cast<HWND>(context), RecoveryFinishedMessage, 0, 0);
    }

    void closeRecoveryHandles()
    {
        if (recoveryWait_) UnregisterWaitEx(std::exchange(recoveryWait_, nullptr), INVALID_HANDLE_VALUE);
        if (recoveryProcess_) CloseHandle(std::exchange(recoveryProcess_, nullptr));
    }

    void finishRepair()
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
        closeRecoveryHandles();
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
        publishStatus();
    }

    std::wstring autoStatus(const manager::Target& target, manager::Decision decision,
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
                : previewSlotRepair(enumerator_.Get(), target);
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

    void updateRecovery(const manager::AudioStatus& snapshot)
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

    HANDLE recoveryProcess_{};
    HANDLE recoveryWait_{};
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
    bool autoEnabled_{};
    manager::AutoRecovery autoRecovery_;
    std::vector<manager::Target> targets_;
    std::vector<TargetAssessment> assessments_;
    manager::AudioStatus latest_;
    void publishStatus()
    {
        uiSnapshot_.publish(latest_, targets_, status_, log_);
    }
    bool closing_{};
    HANDLE editorProcess_{};
    manager::UiSnapshot uiSnapshot_;
};
}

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
