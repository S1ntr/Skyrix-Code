#pragma once

#include <QColor>
#include <QObject>

class QWindow;

namespace skyrix {

// Makes the native window frame match the app theme.
// Windows 11: caption, caption text and border colours via DWM; dark-mode flag on Windows 10.
// Other platforms: no-op for now (macOS unified title bar comes with phase 8 polish).
class WindowChrome : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    Q_INVOKABLE void apply(QWindow *window, const QColor &caption, const QColor &text,
                           const QColor &border, bool dark) const;
};

} // namespace skyrix
