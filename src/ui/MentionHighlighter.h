#pragma once

#include <QColor>
#include <QPointer>
#include <QQuickTextDocument>
#include <QSyntaxHighlighter>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace skyrix::qml {

// QML: colours the @file mentions in a TextEdit/TextArea.
//   MentionHighlighter { document: input.textDocument; ranges: Files.mentionsIn(input.text);
//                        color: Theme.accent }
// `ranges` = [{start, length, color?}, …] in characters of the whole text; a range's own
// color wins over `color` (the voice preview's grey).
class MentionHighlighter : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY changed)
    Q_PROPERTY(QVariantList ranges READ ranges WRITE setRanges NOTIFY changed)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY changed)
    Q_PROPERTY(QColor background READ background WRITE setBackground NOTIFY changed)

public:
    using QObject::QObject;
    QQuickTextDocument *document() const { return m_document; }
    void setDocument(QQuickTextDocument *document);
    QVariantList ranges() const { return m_ranges; }
    void setRanges(const QVariantList &ranges);
    QColor color() const { return m_color; }
    void setColor(const QColor &c);
    QColor background() const { return m_background; }
    void setBackground(const QColor &c);

signals:
    void changed();

private:
    class Impl;
    void apply();

    QPointer<QQuickTextDocument> m_document;
    QPointer<QSyntaxHighlighter> m_impl;
    QVariantList m_ranges;
    QColor m_color{Qt::blue};
    QColor m_background{Qt::transparent};
};

} // namespace skyrix::qml
