#include "Tray.h"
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

struct Tray::MenuRows
{
    std::array<std::wstring, 7> labels;
    bool dark{};
    UINT dpi{96};
    HFONT iconFont{};
};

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
    if (!visibleMenu_ || item.CtlType != ODT_MENU || item.itemData >= visibleMenu_->labels.size()) return false;
    item.itemHeight = MulDiv(34, visibleMenu_->dpi, 96);
    item.itemWidth = MulDiv(340, visibleMenu_->dpi, 96);
    return true;
}

bool Tray::paintMenu(const DRAWITEMSTRUCT& item) const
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

TrayCommand Tray::show(HWND window, POINT& point, const AudioStatus& status, bool repairing)
{
    if (visibleMenu_) return TrayCommand::none;
    const HMENU menu = CreatePopupMenu();
    if (!menu) return TrayCommand::none;
    AppendMenuW(menu, MF_STRING, static_cast<UINT>(TrayCommand::open), L"메인 설정창 열기");
    const auto eq = configuredEq(status);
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
    appendDefault(L"출력", L"O:", status.outputs);
    appendDefault(L"입력", L"I:", status.inputs);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (repairing ? MF_GRAYED : 0), static_cast<UINT>(TrayCommand::recovery), L"수동 복구");
    AppendMenuW(menu, MF_STRING, static_cast<UINT>(TrayCommand::settings), L"설정");
    AppendMenuW(menu, MF_STRING, static_cast<UINT>(TrayCommand::quit), L"종료");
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
    SetForegroundWindow(window);
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
        point.x, point.y, 0, window, nullptr);
    visibleMenu_ = nullptr;
    DestroyMenu(menu);
    if (rows.iconFont) DeleteObject(rows.iconFont);
    if (!IsWindow(window)) return TrayCommand::none;
    PostMessageW(window, WM_NULL, 0, 0);
    return static_cast<TrayCommand>(command);
}
}
