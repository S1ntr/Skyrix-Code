#include "ui/CodeHighlighter.h"

#include <QTextBlock>
#include <QTextDocument>

#include <algorithm>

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
    applyMarks();
}

void CodeHighlighter::setMarks(const QVariantList &marks)
{
    if (marks == m_marks)
        return;
    m_marks = marks;
    applyMarks();
    emit changed();
}

void CodeHighlighter::setMarkLength(int length)
{
    if (length == m_markLength)
        return;
    m_markLength = length;
    applyMarks();
    emit changed();
}

void CodeHighlighter::setMarkColor(const QColor &color)
{
    if (color == m_markColor)
        return;
    m_markColor = color;
    applyMarks();
    emit changed();
}

void CodeHighlighter::applyMarks()
{
    if (!m_highlighter)
        return;
    QList<int> starts;
    starts.reserve(m_marks.size());
    for (const QVariant &v : std::as_const(m_marks))
        starts.append(v.toInt());
    m_highlighter->setMarks(starts, m_markLength, m_markColor);
}

int CodeHighlighter::offsetOf(int line, int character) const
{
    if (!m_document || !m_document->textDocument())
        return -1;
    const QTextBlock b = m_document->textDocument()->findBlockByNumber(line);
    if (!b.isValid())
        return -1;
    return b.position() + std::clamp(character, 0, b.length() - 1);
}

QVariantMap CodeHighlighter::lineColumn(int offset) const
{
    if (!m_document || !m_document->textDocument())
        return {};
    const QTextBlock b = m_document->textDocument()->findBlock(offset);
    if (!b.isValid())
        return {};
    return {{"line", b.blockNumber()}, {"character", offset - b.position()}};
}

} // namespace skyrix::qml
