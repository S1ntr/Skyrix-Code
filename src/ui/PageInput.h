#pragma once

#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace skyrix::qml {

// QML: real input for the browser panel's page, as the agent's browser tools use it. Keys and
// pointer events reach the page as the user's own would (trusted events), not as events a
// script made up, which some pages ignore. Only a page on screen takes them (Chromium drops
// presses sent to a hidden one): the caller falls back to events made in the page.
//   PageInput { id: input }  …  input.press(view, "Ctrl+A")
class PageInput : public QObject {
    Q_OBJECT
    QML_ELEMENT
public:
    using QObject::QObject;
    // A key or a combination ("Enter", "Tab", "Escape", "Ctrl+A", "Shift+Tab", "ArrowDown",
    // "PageDown", a single character such as "y" or "2"): 1 sent, 0 the page cannot take
    // real input now (not on screen), -1 not a key.
    Q_INVOKABLE int press(QQuickItem *view, const QString &keys);
    // The pointer over a point of `view` (item coordinates); false when the page cannot take
    // input yet.
    Q_INVOKABLE bool hover(QQuickItem *view, qreal x, qreal y);
    // A left click at a point of `view` (item coordinates); false when the page cannot take
    // input yet.
    Q_INVOKABLE bool click(QQuickItem *view, qreal x, qreal y);
    // The page can take real input (its input item exists).
    Q_INVOKABLE bool ready(QQuickItem *view) const;
};

} // namespace skyrix::qml
