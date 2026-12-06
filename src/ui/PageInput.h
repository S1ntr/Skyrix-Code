#pragma once

#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace skyrix::qml {

// QML: real input for the browser panel's page, as the agent's browser tools use it. Keys and
// pointer moves reach the page as the user's own would (trusted events), not as events a
// script made up, which many pages ignore.
//   PageInput { id: input }  …  input.press(view, "Ctrl+A")
class PageInput : public QObject {
    Q_OBJECT
    QML_ELEMENT
public:
    using QObject::QObject;
    // A key or a combination ("Enter", "Tab", "Escape", "Ctrl+A", "Shift+Tab", "ArrowDown",
    // "PageDown"); false when it is not one.
    Q_INVOKABLE bool press(QQuickItem *view, const QString &keys);
    // The pointer over a point of `view` (item coordinates).
    Q_INVOKABLE void hover(QQuickItem *view, qreal x, qreal y);
    // A left click at a point of `view` (item coordinates).
    Q_INVOKABLE void click(QQuickItem *view, qreal x, qreal y);
};

} // namespace skyrix::qml
