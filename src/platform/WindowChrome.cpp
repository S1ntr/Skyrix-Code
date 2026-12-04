#include "platform/WindowChrome.h"

#include <QWindow>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#include <windows.h>
#endif

namespace skyrix {

#ifdef Q_OS_WIN
namespace {
// Values from dwmapi.h; defined here so older SDK headers still compile.
constexpr DWORD kUseImmersiveDarkMode = 20; // Windows 10 20H1+
constexpr DWORD kBorderColor = 34;          // Windows 11+
constexpr DWORD kCaptionColor = 35;
constexpr DWORD kTextColor = 36;

COLORREF toColorRef(const QColor &c)
{
    return RGB(c.red(), c.green(), c.blue());
}
} // namespace
#endif

void WindowChrome::apply(QWindow *window, const QColor &caption, const QColor &text,
                         const QColor &border, bool dark) const
{
    if (!window)
        return;
#ifdef Q_OS_WIN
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

} // namespace skyrix
