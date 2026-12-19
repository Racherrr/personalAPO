#pragma once
#include <windows.h>

namespace manager
{
struct AudioStatus;
struct TrayMenu;
enum class TrayCommand : UINT { none, quit, recovery, open, settings, gameKeys };

class Tray
{
public:
    static constexpr UINT message = WM_APP + 2;
    bool addTrayIcon(HWND window);
    void remove(HWND window);
    bool measureMenu(MEASUREITEMSTRUCT& item) const;
    bool paintMenu(const DRAWITEMSTRUCT& item) const;
    TrayCommand show(HWND window, POINT& point, const AudioStatus& status, bool repairing);

private:
    TrayMenu* visibleMenu_{};
};
}
