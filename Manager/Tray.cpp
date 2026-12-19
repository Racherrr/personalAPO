#include "Tray.h"
#include "GameShortcut.h"
#include "TrayMenu.h"
#include "AudioStatus.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shellscalingapi.h>
#include <knownfolders.h>
#include <algorithm>
#include <array>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace manager
{
namespace
{
constexpr UINT TrayId = 1;
NOTIFYICONDATAW trayData(HWND window)
{
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = window;
    data.uID = TrayId;
    return data;
}

std::optional<std::unordered_set<std::string>> configuredEq(const AudioStatus& status)
{
    // Read only when the menu opens. External or malformed configurations
    // cannot establish personalAPO's per-device EQ state.
    if (status.configFile.empty()) return std::nullopt;
    std::ifstream file(std::filesystem::path(status.configFile), std::ios::binary);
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

std::unordered_map<std::wstring, std::wstring> readAliases()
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
}

bool Tray::addTrayIcon(HWND window)
{
    auto icon = trayData(window);
    icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    icon.uCallbackMessage = message;
    icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
    if (!icon.hIcon) icon.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(icon.szTip, L"personalAPO Manager");
    if (!Shell_NotifyIconW(NIM_ADD, &icon)) return false;
    icon.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &icon);
    return true;
}

void Tray::remove(HWND window)
{
    auto icon = trayData(window);
    Shell_NotifyIconW(NIM_DELETE, &icon);
}

bool Tray::measureMenu(MEASUREITEMSTRUCT& item) const
{
    return visibleMenu_ && visibleMenu_->measure(item);
}

bool Tray::paintMenu(const DRAWITEMSTRUCT& item) const
{
    if (!visibleMenu_ || item.CtlType != ODT_MENU) return false;
    visibleMenu_->roundPopup(reinterpret_cast<HMENU>(item.hwndItem));
    return visibleMenu_->paint(item);
}

TrayCommand Tray::show(HWND window, POINT& point, const AudioStatus& status, bool repairing)
{
    if (visibleMenu_) return TrayCommand::none;
    const HMENU menu = CreatePopupMenu();
    if (!menu) return TrayCommand::none;
    AppendMenuW(menu, MF_STRING, static_cast<UINT>(TrayCommand::open), L"편집기 열기");
    const auto eq = configuredEq(status);
    const auto aliases = readAliases();
    TrayMenu popup;
    const auto appendDefault = [&](size_t index, const wchar_t* label, const wchar_t* prefix, const manager::EndpointList& endpoints) {
        auto& row = popup.rows[index];
        if (!endpoints.defaultId) row.label = L"조회 실패";
        else if (endpoints.defaultId->empty()) row.label = L"미연결";
        else
        {
            const auto device = std::find_if(endpoints.active.begin(), endpoints.active.end(),
                [&](const auto& entry) { return entry.id == *endpoints.defaultId; });
            if (device == endpoints.active.end()) row.label = L"장치 확인 대기";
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
                for (const auto ch : name)
                    row.label += ch == L'\t' || ch == L'\n' || ch == L'\r' ? L' ' : ch;
                std::string guid;
                for (auto ch : device->guid)
                    guid += static_cast<char>(ch >= L'A' && ch <= L'F' ? ch + (L'a' - L'A') : ch);
                row.eq = !eq || guid.empty() ? TrayMenu::Eq::unknown :
                    eq->count(guid) ? TrayMenu::Eq::on : TrayMenu::Eq::off;
            }
        }
        std::wstring caption = std::wstring(label) + L" · ";
        for (const auto ch : row.label)
        {
            if (ch == L'&') caption += L'&';
            caption += ch;
        }
        if (row.eq != TrayMenu::Eq::none)
            caption += row.eq == TrayMenu::Eq::on ? L" · EQ 켜짐" :
                row.eq == TrayMenu::Eq::off ? L" · EQ 꺼짐" : L" · EQ 미확인";
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, caption.c_str());
    };
    appendDefault(1, L"기본 출력", L"O:", status.outputs);
    appendDefault(2, L"기본 입력", L"I:", status.inputs);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (repairing ? MF_GRAYED : 0), static_cast<UINT>(TrayCommand::recovery), L"수동 복구");
    AppendMenuW(menu, MF_STRING, static_cast<UINT>(TrayCommand::settings), L"설정");
    AppendMenuW(menu, MF_STRING, static_cast<UINT>(TrayCommand::gameKeys),
        gameKeys::preference() == 1 ? L"게임 단축키 끄기" : L"게임 단축키 켜기");
    AppendMenuW(menu, MF_STRING, static_cast<UINT>(TrayCommand::quit), L"종료");
    if (point.x == -1 && point.y == -1) GetCursorPos(&point);
    UINT dpiX{}, dpiY{};
    if (SUCCEEDED(GetDpiForMonitor(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpiX, &dpiY)))
        popup.dpi = dpiX;
    PWSTR local{};
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
    {
        std::ifstream pref(std::filesystem::path(local) / L"personalAPO" / L"tray-theme", std::ios::binary);
        popup.dark = pref.get() == 'D';
        CoTaskMemFree(local);
    }
    HBRUSH menuBrush{};
    HIGHCONTRASTW contrast{sizeof(HIGHCONTRASTW)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        !(contrast.dwFlags & HCF_HIGHCONTRASTON))
    {
        menuBrush = CreateSolidBrush(popup.surface());
        if (menuBrush)
        {
            MENUINFO appearance{sizeof(MENUINFO)};
            appearance.fMask = MIM_BACKGROUND;
            appearance.hbrBack = menuBrush;
            SetMenuInfo(menu, &appearance);
        }
        popup.createFonts();
        for (UINT i = 0; i < popup.rows.size(); ++i)
        {
            if (i != 1 && i != 2)
            {
                wchar_t label[64]{};
                GetMenuStringW(menu, i, label, ARRAYSIZE(label), MF_BYPOSITION);
                popup.rows[i].label = label;
            }
            MENUITEMINFOW info{sizeof(MENUITEMINFOW)};
            info.fMask = MIIM_FTYPE | MIIM_DATA;
            info.fType = MFT_OWNERDRAW;
            info.dwItemData = i;
            if (i == 3)
            {
                // Owner-draw the divider too; the native separator has a different palette.
                info.fMask |= MIIM_STATE;
                info.fState = MFS_DISABLED;
            }
            SetMenuItemInfoW(menu, i, TRUE, &info);
        }
    }
    visibleMenu_ = &popup;
    SetForegroundWindow(window);
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
        point.x, point.y, 0, window, nullptr);
    visibleMenu_ = nullptr;
    DestroyMenu(menu);
    if (menuBrush) DeleteObject(menuBrush);
    if (!IsWindow(window)) return TrayCommand::none;
    PostMessageW(window, WM_NULL, 0, 0);
    return static_cast<TrayCommand>(command);
}
}
