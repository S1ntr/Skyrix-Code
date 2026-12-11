#include "platform/WindowChrome.h"

#include <QGuiApplication>
#include <QWindow>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#include <windows.h>
#include <windowsx.h>
#endif

namespace skyrix {

#ifdef Q_OS_WIN
namespace {
// Values from dwmapi.h; defined here so older SDK headers still compile.
constexpr DWORD kUseImmersiveDarkMode = 20; // Windows 10 20H1+
constexpr DWORD kCornerPreference = 33;     // Windows 11+
constexpr DWORD kBorderColor = 34;
constexpr DWORD kCaptionColor = 35;
constexpr DWORD kTextColor = 36;
constexpr DWORD kCornerRound = 2;
// Resize band inside the window edge, in 96-dpi pixels.
constexpr int kResizeBorder = 5;
// What the system needs for snap, the shadow, the taskbar menu and the minimize animation.
constexpr LONG_PTR kFrameStyle =
    WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;

COLORREF toColorRef(const QColor &c) { return RGB(c.red(), c.green(), c.blue()); }

bool nativeWindows() { return QGuiApplication::platformName() == QLatin1String("windows"); }
} // namespace
#endif

WindowChrome::~WindowChrome()
{
    if (m_filtering && qApp)
        qApp->removeNativeEventFilter(this);
}

bool WindowChrome::customFrame()
{
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

void WindowChrome::apply(QWindow *window, const QColor &caption, const QColor &text,
                         const QColor &border, bool dark) const
{
    if (!window)
        return;
#ifdef Q_OS_WIN
    if (!nativeWindows())
        return;
    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    const BOOL darkFlag = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, kUseImmersiveDarkMode, &darkFlag, sizeof(darkFlag));
    // These fail harmlessly on Windows 10, which then shows the dark/light frame.
    const COLORREF cap = toColorRef(caption);
    const COLORREF txt = toColorRef(text);
    const COLORREF brd = toColorRef(border);
    DwmSetWindowAttribute(hwnd, kCaptionColor, &cap, sizeof(cap));
    DwmSetWindowAttribute(hwnd, kTextColor, &txt, sizeof(txt));
    DwmSetWindowAttribute(hwnd, kBorderColor, &brd, sizeof(brd));
#else
    Q_UNUSED(caption)
    Q_UNUSED(text)
    Q_UNUSED(border)
    Q_UNUSED(dark)
#endif
}

void WindowChrome::install(QWindow *window)
{
#ifdef Q_OS_WIN
    if (!window || !nativeWindows() || m_window == window)
        return;
    const auto hwnd = reinterpret_cast<HWND>(window->winId()); // before its messages are filtered
    m_window = window;
    if (!m_filtering) {
        qApp->installNativeEventFilter(this);
        m_filtering = true;
    }
    // Qt makes a frameless window a popup: give it back the frame styles. The caption
    // itself disappears in WM_NCCALCSIZE.
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    SetWindowLongPtrW(hwnd, GWL_STYLE, (style & ~WS_POPUP) | kFrameStyle);
    // One pixel of DWM frame keeps the system shadow.
    const MARGINS margins{0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    const DWORD corner = kCornerRound;
    DwmSetWindowAttribute(hwnd, kCornerPreference, &corner, sizeof(corner));
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER |
                     SWP_NOACTIVATE);
#else
    Q_UNUSED(window)
#endif
}

void WindowChrome::toggleMaximized(QWindow *window) const
{
    if (!window)
        return;
#ifdef Q_OS_WIN
    if (nativeWindows()) {
        const auto hwnd = reinterpret_cast<HWND>(window->winId());
        ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
        return;
    }
#endif
    if (window->visibility() == QWindow::Maximized)
        window->showNormal();
    else
        window->showMaximized();
}

void WindowChrome::minimize(QWindow *window) const
{
    if (!window)
        return;
#ifdef Q_OS_WIN
    if (nativeWindows()) {
        ShowWindow(reinterpret_cast<HWND>(window->winId()), SW_MINIMIZE);
        return;
    }
#endif
    window->showMinimized();
}

bool WindowChrome::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
    // No handle: the window is being created, and winId() here would create it again.
    if (!m_window || !m_window->handle() || eventType != "windows_generic_MSG")
        return false;
    auto *msg = static_cast<MSG *>(message);
    const auto hwnd = reinterpret_cast<HWND>(m_window->winId());
    if (msg->hwnd != hwnd)
        return false;
    switch (msg->message) {
    case WM_NCCALCSIZE:
        if (msg->wParam == TRUE) {
            // The whole window is client area. Maximized, the system makes the window
            // larger than the screen by its frame: keep it to the monitor's work area.
            if (IsZoomed(hwnd)) {
                auto *params = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam);
                MONITORINFO info{};
                info.cbSize = sizeof(info);
                if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info))
                    params->rgrc[0] = info.rcWork;
            }
            *result = 0;
            return true;
        }
        return false;
    case WM_NCACTIVATE:
        // Without a visible frame the system would paint the old caption on (de)activation.
        *result = DefWindowProcW(hwnd, msg->message, msg->wParam, -1);
        return true;
    case WM_STYLECHANGING:
        // Qt resets the style on some state changes: keep the frame styles.
        if (msg->wParam == static_cast<WPARAM>(GWL_STYLE)) {
            auto *styles = reinterpret_cast<STYLESTRUCT *>(msg->lParam);
            styles->styleNew = (styles->styleNew & ~WS_POPUP) | kFrameStyle;
        }
        return false;
    case WM_NCHITTEST: {
        // Resize edges; everything else is the app's (QML moves the window itself).
        *result = HTCLIENT;
        if (IsZoomed(hwnd))
            return true;
        POINT pt{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        RECT rc;
        GetWindowRect(hwnd, &rc);
        const int border = MulDiv(kResizeBorder, static_cast<int>(GetDpiForWindow(hwnd)), 96);
        const bool left = pt.x < rc.left + border;
        const bool right = pt.x >= rc.right - border;
        const bool top = pt.y < rc.top + border;
        const bool bottom = pt.y >= rc.bottom - border;
        if (top && left)
            *result = HTTOPLEFT;
        else if (top && right)
            *result = HTTOPRIGHT;
        else if (bottom && left)
            *result = HTBOTTOMLEFT;
        else if (bottom && right)
            *result = HTBOTTOMRIGHT;
        else if (top)
            *result = HTTOP;
        else if (bottom)
            *result = HTBOTTOM;
        else if (left)
            *result = HTLEFT;
        else if (right)
            *result = HTRIGHT;
        return true;
    }
    default:
        return false;
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
    return false;
#endif
}

} // namespace skyrix
