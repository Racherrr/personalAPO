#pragma once

#ifdef Q_OS_WIN
#include <QAbstractButton>
#include <QTabBar>
#include <QWidget>
#include <QtMath>
#include <windows.h>

namespace ui
{
// Only the non-interactive header surface is draggable.
inline bool captionDragArea(QWidget* caption, const QPoint& at)
{
    if (!caption || !caption->rect().contains(at)) return false;
    for (auto* child = caption->childAt(at); child && child != caption; child = child->parentWidget())
        if (qobject_cast<QTabBar*>(child) || qobject_cast<QAbstractButton*>(child)) return false;
    return true;
}

// Shared Windows non-client handling. The window retains its native resize styles.
inline bool integratedCaptionEvent(QWidget& window, QWidget* caption, QWidget* maximize,
    const MSG& event, qintptr* result, bool clientDrag = false)
{
    if (!caption) return false;
    if (event.message == WM_NCCALCSIZE && event.wParam)
    {
        auto& area = reinterpret_cast<NCCALCSIZE_PARAMS*>(event.lParam)->rgrc[0];
        if (IsZoomed(event.hwnd))
        {
            MONITORINFO info{sizeof(MONITORINFO)};
            if (GetMonitorInfoW(MonitorFromWindow(event.hwnd, MONITOR_DEFAULTTONEAREST), &info)) area = info.rcWork;
        }
        *result = 0;
        return true;
    }
    if (event.message == WM_NCACTIVATE)
    {
        *result = DefWindowProcW(event.hwnd, event.message, event.wParam, -1);
        return true;
    }
    if (event.message != WM_NCHITTEST) return false;
    *result = HTCLIENT;
    if (window.isFullScreen()) return true;
    POINT point{static_cast<short>(LOWORD(event.lParam)), static_cast<short>(HIWORD(event.lParam))};
    RECT bounds{};
    GetWindowRect(event.hwnd, &bounds);
    if (!IsZoomed(event.hwnd))
    {
        const auto dpi = GetDpiForWindow(event.hwnd);
        const auto padding = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        const auto x = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + padding;
        const auto y = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + padding;
        const bool left = point.x < bounds.left + x, right = point.x >= bounds.right - x;
        if (point.y < bounds.top + y) *result = left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
        else if (point.y >= bounds.bottom - y) *result = left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
        else if (left) *result = HTLEFT;
        else if (right) *result = HTRIGHT;
        if (*result != HTCLIENT) return true;
    }
    ScreenToClient(event.hwnd, &point);
    const auto dpr = window.devicePixelRatioF();
    const QPoint local(qFloor(point.x / dpr), qFloor(point.y / dpr));
    if (maximize && maximize->rect().contains(maximize->mapFrom(&window, local)))
    {
        *result = HTMAXBUTTON;
        return true;
    }
    const auto at = caption->mapFrom(&window, local);
    if (captionDragArea(caption, at) && !clientDrag) *result = HTCAPTION;
    return true;
}
}
#endif
