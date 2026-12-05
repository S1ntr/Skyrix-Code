#pragma once

#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace skyrix::qml {

// QML: keeps a long TextEdit/TextArea drawn while its Flickable scrolls.
//   TextViewport { text: area; flickable: flick }
// Above ~10 000 characters Qt Quick draws only the part of a text edit inside its viewport
// and is told about scrolling through transform changes, which it can miss (Qt's own note:
// "can be wrong after scrolling"): text below the first screen stays blank. This tells the
// text edit every time the view moves or resizes.
class TextViewport : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickItem *text READ text WRITE setText NOTIFY changed)
    Q_PROPERTY(QQuickItem *flickable READ flickable WRITE setFlickable NOTIFY changed)

public:
    using QObject::QObject;
    QQuickItem *text() const { return m_text; }
    void setText(QQuickItem *text);
    QQuickItem *flickable() const { return m_flickable; }
    void setFlickable(QQuickItem *flickable);

signals:
    void changed();

private slots:
    void refresh();

private:
    QPointer<QQuickItem> m_text;
    QPointer<QQuickItem> m_flickable;
    QMetaObject::Connection m_x, m_y, m_w, m_h;
};

} // namespace skyrix::qml
