#include "ui/MentionHighlighter.h"

#include <QTextBlock>
#include <QTextDocument>

namespace skyrix::qml {

class MentionHighlighter::Impl : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
    struct Range {
        int start, length;
        QColor color; // invalid: the highlighter's own
    };
    QList<Range> ranges;
    QColor color, background;

protected:
    void highlightBlock(const QString &text) override
    {
        const int base = currentBlock().position();
        const int end = base + int(text.size());
        for (const auto &r : std::as_const(ranges)) {
            const int a = std::max(r.start, base), b = std::min(r.start + r.length, end);
            if (a >= b)
                continue;
            QTextCharFormat f;
            f.setForeground(r.color.isValid() ? r.color : color);
            f.setBackground(background);
            setFormat(a - base, b - a, f);
        }
    }
};

void MentionHighlighter::setDocument(QQuickTextDocument *document)
{
    if (document == m_document)
        return;
    delete m_impl;
    m_document = document;
    if (m_document && m_document->textDocument())
        m_impl = new Impl(m_document->textDocument());
    apply();
    emit changed();
}

void MentionHighlighter::setRanges(const QVariantList &ranges)
{
    // Re-highlighting touches the document, which re-evaluates a `ranges` binding on its
    // text: equal ranges must stop here.
    if (ranges == m_ranges)
        return;
    m_ranges = ranges;
    apply();
    emit changed();
}

void MentionHighlighter::setColor(const QColor &c)
{
    m_color = c;
    apply();
    emit changed();
}

void MentionHighlighter::setBackground(const QColor &c)
{
    m_background = c;
    apply();
    emit changed();
}

void MentionHighlighter::apply()
{
    auto *impl = static_cast<Impl *>(m_impl.data());
    if (!impl)
        return;
    impl->ranges.clear();
    for (const QVariant &v : std::as_const(m_ranges)) {
        const QVariantMap m = v.toMap();
        impl->ranges.append({m.value("start").toInt(), m.value("length").toInt(),
                             QColor(m.value("color").toString())});
    }
    impl->color = m_color;
    impl->background = m_background;
    impl->rehighlight();
}

} // namespace skyrix::qml
