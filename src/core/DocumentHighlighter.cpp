#include "core/DocumentHighlighter.h"

#include <QTextDocument>

#include <algorithm>

namespace skyrix {

DocumentHighlighter::DocumentHighlighter(QTextDocument *document) : QSyntaxHighlighter(document)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(150);
    connect(&m_settle, &QTimer::timeout, this, &DocumentHighlighter::retokenize);
    connect(document, &QTextDocument::contentsChange, this,
            [this, document](int position, int removed, int added) {
                if (m_applying || !(removed || added))
                    return;
                // A whole new text (a file opened or reloaded) is coloured at once; typing
                // settles first. Old tokens never colour a new text.
                if (position == 0 && added >= document->characterCount() - 1) {
                    m_settle.stop();
                    m_tokens.clear();
                    QTimer::singleShot(0, this, &DocumentHighlighter::retokenize);
                } else {
                    m_settle.start();
                }
            });
}

void DocumentHighlighter::setLanguage(const QString &language)
{
    if (language == m_language)
        return;
    m_language = language;
    retokenize();
}

void DocumentHighlighter::setColors(const QHash<QString, QColor> &colors)
{
    m_colors = colors;
    m_applying = true;
    rehighlight();
    m_applying = false;
}

void DocumentHighlighter::retokenize()
{
    const QTextDocument *doc = document();
    if (!doc)
        return;
    const QString text = doc->toPlainText();
    m_tokens = text.size() <= kMaxChars && hasSyntax(m_language) ? tokenize(text, m_language)
                                                                 : QList<SyntaxToken>();
    m_applying = true; // rehighlight changes formats, not text
    rehighlight();
    m_applying = false;
}

QTextCharFormat DocumentHighlighter::formatFor(SyntaxToken::Kind kind) const
{
    static const char *names[] = {"text",    "keyword",  "type",        "string", "number",
                                  "comment", "function", "punctuation", "added",  "removed"};
    QTextCharFormat f;
    const QColor c = m_colors.value(QLatin1String(names[kind]));
    if (c.isValid())
        f.setForeground(c);
    return f;
}

void DocumentHighlighter::highlightBlock(const QString &text)
{
    if (m_tokens.isEmpty())
        return;
    const int start = currentBlock().position();
    const int end = start + int(text.size());
    // First token that may reach into this line.
    auto it =
        std::lower_bound(m_tokens.cbegin(), m_tokens.cend(), start,
                         [](const SyntaxToken &t, int pos) { return t.start + t.length <= pos; });
    for (; it != m_tokens.cend() && it->start < end; ++it) {
        const int from = std::max(it->start, start);
        const int to = std::min(it->start + it->length, end);
        if (to > from)
            setFormat(from - start, to - from, formatFor(it->kind));
    }
}

} // namespace skyrix
