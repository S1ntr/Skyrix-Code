#pragma once

#include <QObject>
#include <QtQml/qqmlregistration.h>

#include "core/DevServer.h"

namespace skyrix::qml {

// QML: finds the project's running dev server (core/DevServer). The browser's empty
// state uses it: `busy` while it looks, then found(url, reason) or notFound().
class DevServerProbe : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit DevServerProbe(QObject *parent = nullptr);
    bool busy() const { return m_busy; }
    Q_INVOKABLE void detect(const QString &projectRoot);

signals:
    void busyChanged();
    void found(const QString &url, const QString &reason);
    void notFound();

private:
    DevServerDetector m_detector;
    bool m_busy = false;
    int m_generation = 0;
};

} // namespace skyrix::qml
