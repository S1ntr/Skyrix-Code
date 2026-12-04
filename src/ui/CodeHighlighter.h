#pragma once

#include <QPointer>
#include <QQuickTextDocument>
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

public:
    using QObject::QObject;

    QQuickTextDocument *document() const { return m_document; }
    void setDocument(QQuickTextDocument *document);
    QString language() const { return m_language; }
    void setLanguage(const QString &language);
    QVariantMap colors() const { return m_colors; }
    void setColors(const QVariantMap &colors);

signals:
    void changed();

private:
    void apply();

    QPointer<QQuickTextDocument> m_document;
    QPointer<DocumentHighlighter> m_highlighter;
    QString m_language;
    QVariantMap m_colors;
};

} // namespace skyrix::qml
