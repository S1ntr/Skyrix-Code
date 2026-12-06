#pragma once

#include <QAbstractNativeEventFilter>
#include <QColor>
#include <QObject>
#include <QPointer>

class QWindow;

namespace skyrix {

// Makes the native window frame match the app theme.
// Windows: the app draws its own title bar (customFrame). The window stays a normal
// resizable window for the system (snap, shadow, minimize animation): only the caption
// is taken over by the client area. QML moves the window (startSystemMove) and draws the
// minimize/maximize/close buttons; here only the resize edges and the frame.
// Windows 11 also gets the border colour via DWM.
// Other platforms: the system title bar.
class WindowChrome : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
    Q_PROPERTY(bool customFrame READ customFrame CONSTANT)

public:
    using QObject::QObject;
    ~WindowChrome() override;

    // True where the app draws its own title bar (Windows).
    static bool customFrame();

    Q_INVOKABLE void apply(QWindow *window, const QColor &caption, const QColor &text,
                           const QColor &border, bool dark) const;
    // Takes over the frame of `window` (created with Qt.FramelessWindowHint). No-op elsewhere.
    Q_INVOKABLE void install(QWindow *window);
    // Maximize or restore through the system (Qt only resizes a frameless window, which
    // the system then does not treat as maximized: no snap, no drag out of maximized).
    Q_INVOKABLE void toggleMaximized(QWindow *window) const;
    Q_INVOKABLE void minimize(QWindow *window) const;

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    QPointer<QWindow> m_window;
    bool m_filtering = false;
};

} // namespace skyrix
