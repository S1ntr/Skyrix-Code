#include "core/DocumentHighlighter.h"

#include <QTextBlock>
#include <QTextLayout>

#include <algorithm>

namespace skyrix {

namespace {

// `ranges` (sorted, not overlapping) with `marks` added as a background, cut into pieces
// so that no two ranges overlap.
QList<QTextLayout::FormatRange> withMarks(const QList<QTextLayout::FormatRange> &ranges,
                                          const QList<std::pair<int, int>> &marks,
                                          const QColor &background)
{
    QList<int> cuts;
    for (const auto &r : ranges)
        cuts << r.start << r.start + r.length;
    for (const auto &[a, b] : marks)
        cuts << a << b;
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    QList<QTextLayout::FormatRange> out;
    qsizetype r = 0, m = 0;
    for (qsizetype i = 0; i + 1 < cuts.size(); ++i) {
        const int a = cuts[i], b = cuts[i + 1];
        while (r < ranges.size() && ranges[r].start + ranges[r].length <= a)
            ++r;
        while (m < marks.size() && marks[m].second <= a)
            ++m;
        const bool inRange = r < ranges.size() && ranges[r].start <= a;
        const bool inMark = m < marks.size() && marks[m].first <= a;
        if (!inRange && !inMark)
            continue;
        QTextCharFormat f = inRange ? ranges[r].format : QTextCharFormat();
        if (inMark)
            f.setBackground(background);
        out.append({a, b - a, f});
    }
    return out;
}

} // namespace

DocumentHighlighter::DocumentHighlighter(QTextDocument *document)
    : QObject(document), m_document(document)
{
    m_slice.setSingleShot(true);
    m_slice.setInterval(0);
    connect(&m_slice, &QTimer::timeout, this, &DocumentHighlighter::applySlice);
    m_settle.setSingleShot(true);
    m_settle.setInterval(150);
    connect(&m_settle, &QTimer::timeout, this, &DocumentHighlighter::retokenize);
    connect(document, &QTextDocument::contentsChange, this,
            [this](int position, int removed, int added) {
                if (m_applying || !(removed || added) || !m_document)
                    return;
                // A whole new text (a file opened or reloaded) is coloured at once; typing
                // settles first.
                if (position == 0 && added >= m_document->characterCount() - 1) {
                    m_settle.stop();
                    if (!m_scheduled) {
                        m_scheduled = true;
                        QTimer::singleShot(0, this, [this] {
                            m_scheduled = false;
                            retokenize();
                        });
                    }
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
    apply();
}

void DocumentHighlighter::setMarks(const QList<int> &starts, int length, const QColor &background)
{
    if (starts == m_marks && length == m_markLength && background == m_markColor)
        return;
    m_marks = starts;
    m_markLength = length;
    m_markColor = background;
    apply();
}

void DocumentHighlighter::retokenize()
{
    if (!m_document)
        return;
    const QString text = m_document->toPlainText();
    m_tokens = text.size() <= kMaxChars && hasSyntax(m_language) ? tokenize(text, m_language)
                                                                 : QList<SyntaxToken>();
    apply();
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

void DocumentHighlighter::apply()
{
    // From the top, in slices: the first screen is coloured at once, the rest on the next
    // turns of the event loop, so a long file never holds the UI.
    m_applyFrom = 0;
    m_tokenAt = 0;
    m_markAt = 0;
    applySlice();
}

void DocumentHighlighter::applySlice()
{
    if (!m_document)
        return;
    // The formats of each line, from the tokens that reach into it; only lines whose colours
    // change are touched, and the document reports one change covering them.
    int from = -1, to = -1;
    int lines = 0;
    QTextBlock block = m_document->findBlockByNumber(m_applyFrom);
    for (; block.isValid() && lines < kSliceLines; block = block.next(), ++lines) {
        const int start = block.position();
        const int end = start + block.length() - 1; // without the line break
        QList<QTextLayout::FormatRange> ranges;
        // Tokens are in order: skip those that end before this line.
        while (m_tokenAt < m_tokens.size() &&
               m_tokens[m_tokenAt].start + m_tokens[m_tokenAt].length <= start)
            ++m_tokenAt;
        for (qsizetype t = m_tokenAt; t < m_tokens.size() && m_tokens[t].start < end; ++t) {
            const int a = std::max(m_tokens[t].start, start);
            const int b = std::min(m_tokens[t].start + m_tokens[t].length, end);
            if (b > a)
                ranges.append({a - start, b - a, formatFor(m_tokens[t].kind)});
        }
        // Marks behind the text: the line is cut where tokens and marks begin and end, so
        // a mark inside a coloured token keeps the colour (overlapping ranges do not merge).
        if (m_markLength > 0) {
            while (m_markAt < m_marks.size() && m_marks[m_markAt] + m_markLength <= start)
                ++m_markAt;
            QList<std::pair<int, int>> marks; // line-relative [a, b)
            for (qsizetype i = m_markAt; i < m_marks.size() && m_marks[i] < end; ++i) {
                const int a = std::max(m_marks[i], start) - start;
                const int b = std::min(m_marks[i] + m_markLength, end) - start;
                if (b > a)
                    marks.append({a, b});
            }
            if (!marks.isEmpty())
                ranges = withMarks(ranges, marks, m_markColor);
        }
        QTextLayout *layout = block.layout();
        if (!layout || layout->formats() == ranges)
            continue;
        layout->setFormats(ranges);
        if (from < 0)
            from = start;
        to = start + block.length();
    }
    m_applyFrom += lines;
    if (from >= 0) {
        m_applying = true;
        m_document->markContentsDirty(from, to - from);
        m_applying = false;
    }
    if (block.isValid())
        m_slice.start(); // the rest after this frame
}

} // namespace skyrix
