#include "app/MarkdownService.h"

#include <QClipboard>
#include <QGuiApplication>

#include "core/Markdown.h"
#include "core/SyntaxHighlighter.h"

namespace skyrix {

QVariantList MarkdownService::parse(const QString &markdown, const QVariantMap &style) const
{
    MarkdownStyle s;
    if (style.contains("codeFg")) s.codeFg = style.value("codeFg").toString();
    if (style.contains("codeBg")) s.codeBg = style.value("codeBg").toString();
    if (style.contains("link")) s.link = style.value("link").toString();
    if (style.contains("mono")) s.monoFamily = style.value("mono").toString();
    return parseMarkdown(markdown, s);
}

QString MarkdownService::highlight(const QString &code, const QString &language, const QVariantMap &c) const
{
    SyntaxColors col;
    col.text = c.value("text").toString();
    col.keyword = c.value("keyword").toString();
    col.type = c.value("type").toString();
    col.string = c.value("string").toString();
    col.number = c.value("number").toString();
    col.comment = c.value("comment").toString();
    col.function = c.value("function").toString();
    col.punctuation = c.value("punctuation").toString();
    col.added = c.value("added").toString();
    col.removed = c.value("removed").toString();
    return highlightCode(code, language, col);
}

QString MarkdownService::languageName(const QString &language) const
{
    const QString n = languageDisplayName(language);
    return n.isEmpty() ? language : n;
}

void MarkdownService::copy(const QString &text) const
{
    if (auto *cb = QGuiApplication::clipboard())
        cb->setText(text);
}

} // namespace skyrix
