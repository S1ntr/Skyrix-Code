#pragma once

#include <QColor>
#include <QPointer>
#include <QQuickTextDocument>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "core/DocumentHighlighter.h"

namespace skyrix::qml {

// QML: syntax colours for a TextEdit/TextArea.
//   CodeHighlighter { document: area.textDocument; language: "cpp"; colors: {...} }
class CodeHighlighter : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY changed)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors WRITE setColors NOTIFY changed)
    // Search matches drawn behind the text: start offsets, `markLength` long.
    Q_PROPERTY(QVariantList marks READ marks WRITE setMarks NOTIFY changed)
    Q_PROPERTY(int markLength READ markLength WRITE setMarkLength NOTIFY changed)
    Q_PROPERTY(QColor markColor READ markColor WRITE setMarkColor NOTIFY changed)

public:
    using QObject::QObject;

    QQuickTextDocument *document() const { return m_document; }
    void setDocument(QQuickTextDocument *document);
    QString language() const { return m_language; }
    void setLanguage(const QString &language);
    QVariantMap colors() const { return m_colors; }
    void setColors(const QVariantMap &colors);
    QVariantList marks() const { return m_marks; }
    void setMarks(const QVariantList &marks);
    int markLength() const { return m_markLength; }
    void setMarkLength(int length);
    QColor markColor() const { return m_markColor; }
    void setMarkColor(const QColor &color);
    // A document offset as {line, character} (0-based) and back.
    Q_INVOKABLE QVariantMap lineColumn(int offset) const;
    Q_INVOKABLE int offsetOf(int line, int character) const;

signals:
    void changed();

private:
    void apply();
    void applyMarks();

    QPointer<QQuickTextDocument> m_document;
    QPointer<DocumentHighlighter> m_highlighter;
    QString m_language;
    QVariantMap m_colors;
    QVariantList m_marks;
    int m_markLength = 0;
    QColor m_markColor;
};

} // namespace skyrix::qml
