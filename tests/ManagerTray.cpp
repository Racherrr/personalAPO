#include "Manager/TrayMenu.h"
#include <cstdlib>
#include <fstream>

static bool render(UINT dpi, bool dark)
{
    manager::TrayMenu menu;
    menu.dark = dark;
    menu.dpi = dpi;
    menu.createFonts();
    if (!menu.body || !menu.title || !menu.icon || !menu.caption) return false;
    menu.rows[0].label = L"편집기 열기";
    menu.rows[1] = {L"스피커(Realtek(R) Audio)", manager::TrayMenu::Eq::on};
    menu.rows[2] = {dpi == 96 ? L"마이크(Criter CRT)" : L"마이크 & USB Audio 아주 긴 장치 별칭 테스트", manager::TrayMenu::Eq::off};
    menu.rows[4].label = L"수동 복구";
    menu.rows[5].label = L"설정";
    menu.rows[6].label = L"게임 단축키 켜기";
    menu.rows[7].label = L"종료";

    MEASUREITEMSTRUCT size{ODT_MENU};
    size.itemData = menu.rows.size();
    if (menu.measure(size)) return false;
    int height = 0;
    for (size.itemData = 0; size.itemData < menu.rows.size(); ++size.itemData)
    {
        if (!menu.measure(size) || size.itemHeight == 0) return false;
        height += size.itemHeight;
    }
    const int width = size.itemWidth;
    auto region = menu.cornerRegion(width, height);
    if (!region) return false;
    const bool rounded = !PtInRegion(region, 0, 0) && !PtInRegion(region, width - 1, height - 1) &&
        PtInRegion(region, width / 2, 0) && PtInRegion(region, 0, height / 2);
    DeleteObject(region);
    if (!rounded) return false;
    BITMAPINFO info{};
    auto& header = info.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = width;
    header.biHeight = -height;
    header.biPlanes = 1;
    header.biBitCount = 32;
    auto dc = CreateCompatibleDC(nullptr);
    void* pixels{};
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!dc || !bitmap || !pixels) return false;
    auto previous = SelectObject(dc, bitmap);
    DRAWITEMSTRUCT draw{ODT_MENU};
    draw.hDC = dc;
    for (size.itemData = 0; size.itemData < menu.rows.size(); ++size.itemData)
    {
        if (!menu.measure(size)) return false;
        draw.itemData = size.itemData;
        draw.itemState = size.itemData == 5 ? ODS_SELECTED : 0;
        draw.rcItem = {0, draw.rcItem.bottom, width, draw.rcItem.bottom + LONG(size.itemHeight)};
        if (!menu.paint(draw) || GetPixel(dc, 0, draw.rcItem.top) != menu.surface()) return false;
        if (draw.itemData == 1 || draw.itemData == 2)
            if (GetPixel(dc, width - menu.px(24), draw.rcItem.top + menu.px(27)) == menu.surface()) return false;
    }
    if (std::getenv("PERSONALAPO_CAPTURE_LAYOUT"))
    {
        std::ofstream file(std::string(dark ? "tray-dark-" : "tray-light-") + std::to_string(dpi) + ".bmp", std::ios::binary);
        BITMAPFILEHEADER bmp{};
        bmp.bfType = 0x4d42;
        bmp.bfOffBits = sizeof(bmp) + sizeof(header);
        bmp.bfSize = bmp.bfOffBits + width * height * 4;
        file.write(reinterpret_cast<char*>(&bmp), sizeof(bmp));
        file.write(reinterpret_cast<char*>(&header), sizeof(header));
        file.write(static_cast<char*>(pixels), width * height * 4);
        if (!file) return false;
    }
    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return true;
}

static bool nativePopup()
{
    static manager::TrayMenu popup;
    WNDCLASSW type{};
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"PersonalApoTestPopup";
    type.lpfnWndProc = [](HWND owner, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
        if (msg == WM_MEASUREITEM) return popup.measure(*reinterpret_cast<MEASUREITEMSTRUCT*>(l));
        if (msg == WM_DRAWITEM)
        {
            auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
            popup.roundPopup(reinterpret_cast<HMENU>(item.hwndItem));
            return popup.paint(item);
        }
        if (msg == WM_TIMER) { EndMenu(); return 0; }
        return DefWindowProcW(owner, msg, w, l);
    };
    if (!RegisterClassW(&type)) return false;
    auto owner = CreateWindowW(type.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, type.hInstance, nullptr);
    auto menu = CreatePopupMenu();
    if (!owner || !menu || !SetTimer(owner, 1, 150, nullptr)) return false;
    popup.createFonts();
    for (UINT i = 0; i < popup.rows.size(); ++i)
        AppendMenuW(menu, MF_OWNERDRAW, i + 1, reinterpret_cast<LPCWSTR>(static_cast<UINT_PTR>(i)));
    TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, 0, 0, 0, owner, nullptr);
    KillTimer(owner, 1);
    DestroyMenu(menu);
    DestroyWindow(owner);
    return popup.rounded;
}

int main()
{
    if (std::getenv("PERSONALAPO_TEST_NATIVE_MENU") && !nativePopup()) return 2;
    for (UINT dpi : {96u, 120u, 144u, 192u})
        if (!render(dpi, false) || !render(dpi, true)) return 1;
    return 0;
}
