#pragma once

#include <QPointer>
#include <QQuickItem>
#include <QVariantList>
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
    // Line numbers of the lines in view: [{n, y}] (y in the text's document, a wrapped line
    // once at its first row), and the number of lines (for the gutter's width).
    Q_PROPERTY(QVariantList lines READ lines NOTIFY linesChanged)
    Q_PROPERTY(int lineCount READ lineCount NOTIFY lineCountChanged)

public:
    using QObject::QObject;
    QQuickItem *text() const { return m_text; }
    void setText(QQuickItem *text);
    QQuickItem *flickable() const { return m_flickable; }
    void setFlickable(QQuickItem *flickable);

    QVariantList lines() const { return m_lines; }
    int lineCount() const { return m_lineCount; }

signals:
    void changed();
    void linesChanged();
    void lineCountChanged();

private slots:
    void refresh();
    void updateLines();

private:
    QPointer<QQuickItem> m_text;
    QPointer<QQuickItem> m_flickable;
    QMetaObject::Connection m_x, m_y, m_w, m_h, m_doc;
    QVariantList m_lines;
    int m_lineCount = 0;
    bool m_linesQueued = false;
    void queueLines();
};

} // namespace skyrix::qml
