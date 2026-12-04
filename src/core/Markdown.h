#pragma once

#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace skyrix {

// Colours used inside generated rich text (inline code, links, quotes).
struct MarkdownStyle {
    QString codeFg = QStringLiteral("#EDEDED");
    QString codeBg = QStringLiteral("#1C1C1C");
    QString link = QStringLiteral("#4D9BFF");
    QString monoFamily = QStringLiteral("JetBrains Mono");
};

// GitHub-flavoured Markdown → block list for QML rendering (md4c parser).
// Blocks: { type: "p"|"h"|"code"|"quote"|"list"|"table"|"hr", ... }
//   p:     html
//   h:     level, html
//   code:  lang, code (raw text)
//   quote: blocks
//   list:  ordered, start, items: [{ html, task (-1 none, 0 open, 1 done), blocks }]
//   table: align: ["left"|"center"|"right"|""], header: [html], rows: [[html]]
// Inline: bold, italic, strikethrough, inline code, links, autolinks, and the
// HTML tags u/ins/sub/sup/kbd/mark/br. Any other raw HTML is shown as text.
QVariantList parseMarkdown(const QString &markdown, const MarkdownStyle &style = {});

} // namespace skyrix
