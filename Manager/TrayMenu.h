#pragma once
#include <windows.h>
#include <array>
#include <string>

namespace manager
{
// Own the GDI resources for one popup. The native strings remain available in high contrast.
struct TrayMenu
{
    enum class Eq { none, unknown, on, off };
    struct Row
    {
        std::wstring label;
        Eq eq{};
    };
    std::array<Row, 8> rows{};
    bool dark{};
    UINT dpi{96};
    bool rounded{};

    HRGN cornerRegion(int width, int height) const
    {
        const int diameter = px(18);
        return CreateRoundRectRgn(0, 0, width + 1, height + 1, diameter, diameter);
    }

    void roundPopup(HMENU menu)
    {
        if (rounded || !menu) return;
        // TrackPopupMenu owns the native window. Restrict clipping to this thread's exact menu.
        struct Lookup { HMENU menu; HWND window; } lookup{menu, nullptr};
        EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM data) -> BOOL {
            auto& match = *reinterpret_cast<Lookup*>(data);
            wchar_t name[32]{};
            MENUBARINFO info{sizeof(info)};
            if (GetClassNameW(window, name, ARRAYSIZE(name)) && !wcscmp(name, L"#32768") &&
                GetMenuBarInfo(window, OBJID_CLIENT, 0, &info) && info.hMenu == match.menu)
            {
                match.window = window;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&lookup));
        RECT bounds{};
        if (!lookup.window || !GetWindowRect(lookup.window, &bounds)) return;
        const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
        if (width < px(32) || height < px(32)) return;
        if (auto region = cornerRegion(width, height))
        {
            rounded = true;
            if (!SetWindowRgn(lookup.window, region, TRUE)) { DeleteObject(region); rounded = false; }
        }
    }
    HFONT icon{}, body{}, title{}, caption{};

    TrayMenu() = default;
    TrayMenu(const TrayMenu&) = delete;
    TrayMenu& operator=(const TrayMenu&) = delete;
    ~TrayMenu()
    {
        for (auto font : {icon, body, title, caption}) if (font) DeleteObject(font);
    }

    int px(int value) const { return MulDiv(value, dpi, 96); }
    COLORREF surface() const { return dark ? RGB(31,37,43) : RGB(250,249,244); }

    void createFonts()
    {
        const auto font = [this](int size, int weight, const wchar_t* face) {
            return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
        };
        icon = font(16, FW_NORMAL, L"Segoe MDL2 Assets");
        body = font(14, FW_NORMAL, L"Malgun Gothic");
        title = font(14, FW_BOLD, L"Malgun Gothic");
        caption = font(12, FW_NORMAL, L"Malgun Gothic");
    }

    bool measure(MEASUREITEMSTRUCT& item) const
    {
        if (item.CtlType != ODT_MENU || item.itemData >= rows.size()) return false;
        static constexpr int heights[]{44, 54, 54, 11, 37, 37, 37, 39};
        static_assert(ARRAYSIZE(heights) == std::tuple_size_v<decltype(rows)>);
        item.itemHeight = px(heights[item.itemData]);
        item.itemWidth = px(328);
        return true;
    }

    bool paint(const DRAWITEMSTRUCT& item) const
    {
        if (item.CtlType != ODT_MENU || item.itemData >= rows.size()) return false;
        const auto i = item.itemData;
        const auto& row = rows[i];
        const bool device = i == 1 || i == 2;
        const bool selected = !device && !(item.itemState & (ODS_DISABLED | ODS_GRAYED)) && (item.itemState & ODS_SELECTED);
        const COLORREF ink = dark ? RGB(242,246,247) : RGB(25,41,36);
        const COLORREF muted = dark ? RGB(173,187,197) : RGB(81,100,92);
        const COLORREF accent = dark ? RGB(118,233,201) : RGB(6,95,76);
        const COLORREF tint = dark ? RGB(30,72,65) : RGB(211,239,226);
        const COLORREF neutral = dark ? RGB(52,62,71) : RGB(230,233,227);
        const auto dc = item.hDC;
        const auto saved = SaveDC(dc);
        if (!saved) return false;
        auto brush = reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        SelectObject(dc, brush);
        SelectObject(dc, GetStockObject(NULL_PEN));
        SetBkMode(dc, TRANSPARENT);
        auto fill = [&](const RECT& r, COLORREF color, int diameter = 0) {
            SetDCBrushColor(dc, color);
            if (diameter) RoundRect(dc, r.left, r.top, r.right, r.bottom, px(diameter), px(diameter));
            else FillRect(dc, &r, brush);
        };
        const auto fallback = GetCurrentObject(dc, OBJ_FONT);
        auto text = [&](RECT r, const wchar_t* label, HFONT font, COLORREF color, UINT align = DT_LEFT) {
            SelectObject(dc, font ? static_cast<HGDIOBJ>(font) : fallback);
            SetTextColor(dc, color);
            DrawTextW(dc, label, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | align);
        };
        const auto r = item.rcItem;
        const auto mid = (r.top + r.bottom) / 2;
        fill(r, surface());
        if (i == 3)
        {
            fill({r.left + px(16), mid, r.right - px(16), mid + px(1)}, neutral);
            RestoreDC(dc, saved);
            return true;
        }
        if (selected)
        {
            auto hover = r;
            InflateRect(&hover, -px(6), -px(2));
            fill(hover, tint, 12);
        }
        static constexpr const wchar_t* icons[]{L"\uE8A7", L"\uE767", L"\uE720", L"", L"\uE777", L"\uE713", L"\uE765", L"\uE8BB"};
        static_assert(ARRAYSIZE(icons) == std::tuple_size_v<decltype(rows)>);
        text({r.left + px(13), r.top, r.left + px(37), r.bottom}, icons[i], icon,
            i == 0 || selected || row.eq == Eq::on ? accent : muted, DT_CENTER);
        RECT label{r.left + px(46), r.top, r.right - px(16), r.bottom};
        if (device)
        {
            if (row.eq != Eq::none)
            {
                RECT badge{label.right - px(70), mid - px(12), label.right, mid + px(12)};
                const bool on = row.eq == Eq::on;
                fill(badge, on ? tint : neutral, 24);
                text(badge, on ? L"EQ 켜짐" : row.eq == Eq::off ? L"EQ 꺼짐" : L"EQ 미확인",
                    caption, on ? accent : muted, DT_CENTER);
                label.right = badge.left - px(10);
            }
            label.top = mid - px(20);
            label.bottom = mid - px(2);
            text(label, i == 1 ? L"기본 출력" : L"기본 입력", caption, muted);
            label.top = mid - px(2);
            label.bottom = mid + px(20);
        }
        text(label, row.label.c_str(), i == 0 ? title : body,
            i == 4 && (item.itemState & (ODS_DISABLED | ODS_GRAYED)) ? muted : ink);
        RestoreDC(dc, saved);
        return true;
    }
};
}
