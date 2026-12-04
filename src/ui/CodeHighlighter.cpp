#include "ui/CodeHighlighter.h"

#include <QTextDocument>

namespace skyrix::qml {

void CodeHighlighter::setDocument(QQuickTextDocument *document)
{
    if (document == m_document)
        return;
    delete m_highlighter;
    m_document = document;
    if (m_document && m_document->textDocument())
        m_highlighter = new DocumentHighlighter(m_document->textDocument());
    apply();
    emit changed();
}

void CodeHighlighter::setLanguage(const QString &language)
{
    if (language == m_language)
        return;
    m_language = language;
    apply();
    emit changed();
}

void CodeHighlighter::setColors(const QVariantMap &colors)
{
    if (colors == m_colors)
        return;
    m_colors = colors;
    apply();
    emit changed();
}

void CodeHighlighter::apply()
{
    if (!m_highlighter)
        return;
    QHash<QString, QColor> c;
    for (auto it = m_colors.cbegin(); it != m_colors.cend(); ++it)
        c.insert(it.key(), QColor(it.value().toString()));
    m_highlighter->setColors(c);
    m_highlighter->setLanguage(m_language);
}

} // namespace skyrix::qml
