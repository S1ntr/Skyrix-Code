#include "app/MarkdownService.h"

#include <QClipboard>
#include <QGuiApplication>

#include <QFileInfo>
#include <QJsonArray>

#include "core/EditPatch.h"
#include "core/Markdown.h"
#include "core/SyntaxHighlighter.h"

namespace skyrix {

QVariantList MarkdownService::parse(const QString &markdown, const QVariantMap &style) const
{
    MarkdownStyle s;
    if (style.contains("codeFg"))
        s.codeFg = style.value("codeFg").toString();
    if (style.contains("codeBg"))
        s.codeBg = style.value("codeBg").toString();
    if (style.contains("link"))
        s.link = style.value("link").toString();
    if (style.contains("mono"))
        s.monoFamily = style.value("mono").toString();
    return parseMarkdown(markdown, s);
}

QString MarkdownService::highlight(const QString &code, const QString &language,
                                   const QVariantMap &c) const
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

QVariantList MarkdownService::patchRows(const QVariantList &patch, const QString &path,
                                        const QVariantMap &c) const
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
    QList<PatchRow> rows = skyrix::patchRows(QJsonArray::fromVariantList(patch));
    for (PatchRow &r : rows) // a tab as the editor shows it
        r.text.replace(QLatin1Char('\t'), QStringLiteral("    "));
    // Each side lexed as the file reads: the old one (context and removed lines) and the
    // new one (context and added lines). A patch over several files: by each file's type.
    QString language = QFileInfo(path).suffix();
    QStringList oldSide, newSide;
    for (const PatchRow &r : rows) {
        if (r.kind == PatchRow::Context || r.kind == PatchRow::Removed)
            oldSide << r.text;
        if (r.kind == PatchRow::Context || r.kind == PatchRow::Added)
            newSide << r.text;
        if (r.kind == PatchRow::File)
            language = QFileInfo(r.text).suffix(); // the last one; good enough for colours
    }
    const QStringList oldHtml = highlightLines(oldSide, language, col);
    const QStringList newHtml = highlightLines(newSide, language, col);
    QVariantList out;
    out.reserve(rows.size());
    qsizetype oi = 0, ni = 0;
    for (const PatchRow &r : rows) {
        QString k, html;
        switch (r.kind) {
        case PatchRow::Context:
            k = QStringLiteral(" ");
            html = newHtml.value(ni++);
            ++oi;
            break;
        case PatchRow::Added:
            k = QStringLiteral("+");
            html = newHtml.value(ni++);
            break;
        case PatchRow::Removed:
            k = QStringLiteral("-");
            html = oldHtml.value(oi++);
            break;
        case PatchRow::Gap:
            k = QStringLiteral("gap");
            break;
        case PatchRow::File:
            k = QStringLiteral("file");
            break;
        }
        out.append(QVariantMap{{"k", k},
                               {"o", r.oldLine},
                               {"n", r.newLine},
                               {"html", html},
                               {"text", r.text},
                               {"len", int(r.text.size())}});
    }
    return out;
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
