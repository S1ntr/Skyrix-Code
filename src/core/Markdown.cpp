#include "core/Markdown.h"

#include <QRegularExpression>

#include <memory>
#include <vector>

extern "C" {
#include "md4c.h"
}

namespace skyrix {

namespace {

struct Node {
    MD_BLOCKTYPE type = MD_BLOCK_DOC;
    QString html; // inline content of this block
    QString code; // code block raw text
    QString lang;
    int level = 0;
    bool ordered = false;
    int start = 1;
    int task = -1;
    QString align;
    std::vector<std::unique_ptr<Node>> children;
};

struct Ctx {
    MarkdownStyle style;
    Node root;
    std::vector<Node *> stack;
    QString linkHref; // for permissive autolinks
    Node *top() { return stack.back(); }
};

QString attr(const MD_ATTRIBUTE &a)
{
    QString out;
    if (!a.text)
        return out;
    for (unsigned i = 0; i < a.size; ++i) {
        // Concatenate substrings; entities kept as written (Qt rich text decodes them).
        out += QString::fromUtf8(a.text + a.substr_offsets[i],
                                 int(a.substr_offsets[i + 1] - a.substr_offsets[i]));
        if (a.substr_offsets[i + 1] >= a.size)
            break;
    }
    return out;
}

bool safeUrl(const QString &url)
{
    const QString l = url.trimmed().toLower();
    return l.startsWith("http://") || l.startsWith("https://") || l.startsWith("mailto:") ||
           l.startsWith('#') || (!l.contains(':'));
}

int enterBlock(MD_BLOCKTYPE type, void *detail, void *userdata)
{
    auto *ctx = static_cast<Ctx *>(userdata);
    if (type == MD_BLOCK_DOC) {
        ctx->stack.push_back(&ctx->root);
        return 0;
    }
    auto node = std::make_unique<Node>();
    node->type = type;
    switch (type) {
    case MD_BLOCK_H:
        node->level = int(static_cast<MD_BLOCK_H_DETAIL *>(detail)->level);
        break;
    case MD_BLOCK_OL: {
        node->ordered = true;
        node->start = int(static_cast<MD_BLOCK_OL_DETAIL *>(detail)->start);
        break;
    }
    case MD_BLOCK_LI: {
        auto *d = static_cast<MD_BLOCK_LI_DETAIL *>(detail);
        if (d->is_task)
            node->task = (d->task_mark == 'x' || d->task_mark == 'X') ? 1 : 0;
        break;
    }
    case MD_BLOCK_CODE: {
        auto *d = static_cast<MD_BLOCK_CODE_DETAIL *>(detail);
        node->lang = attr(d->lang).trimmed().toLower();
        break;
    }
    case MD_BLOCK_TH:
    case MD_BLOCK_TD: {
        auto *d = static_cast<MD_BLOCK_TD_DETAIL *>(detail);
        node->align = d->align == MD_ALIGN_LEFT     ? "left"
                      : d->align == MD_ALIGN_CENTER ? "center"
                      : d->align == MD_ALIGN_RIGHT  ? "right"
                                                    : "";
        break;
    }
    default:
        break;
    }
    Node *raw = node.get();
    ctx->top()->children.push_back(std::move(node));
    ctx->stack.push_back(raw);
    return 0;
}

int leaveBlock(MD_BLOCKTYPE, void *, void *userdata)
{
    auto *ctx = static_cast<Ctx *>(userdata);
    ctx->stack.pop_back();
    return 0;
}

int enterSpan(MD_SPANTYPE type, void *detail, void *userdata)
{
    auto *ctx = static_cast<Ctx *>(userdata);
    QString &h = ctx->top()->html;
    switch (type) {
    case MD_SPAN_EM:
        h += "<i>";
        break;
    case MD_SPAN_STRONG:
        h += "<b>";
        break;
    case MD_SPAN_DEL:
        h += "<s>";
        break;
    case MD_SPAN_U:
        h += "<u>";
        break;
    case MD_SPAN_CODE:
        // The tint covers exactly the code: no spaces around it (rich text has no padding, and
        // any space added for one comes out as a visible gap before the next word or stop).
        h += QStringLiteral(
                 "<span style=\"font-family:'%1'; color:%2; background-color:%3;\">")
                 .arg(ctx->style.monoFamily, ctx->style.codeFg, ctx->style.codeBg);
        break;
    case MD_SPAN_A: {
        auto *d = static_cast<MD_SPAN_A_DETAIL *>(detail);
        const QString href = attr(d->href);
        h += safeUrl(href)
                 ? QStringLiteral("<a href=\"%1\" style=\"color:%2; text-decoration:none;\">")
                       .arg(href.toHtmlEscaped(), ctx->style.link)
                 : QStringLiteral("<a>");
        break;
    }
    case MD_SPAN_IMG: {
        auto *d = static_cast<MD_SPAN_IMG_DETAIL *>(detail);
        const QString src = attr(d->src);
        h += QStringLiteral("<a href=\"%1\" style=\"color:%2;\">[image: ")
                 .arg(src.toHtmlEscaped(), ctx->style.link);
        break;
    }
    default:
        break;
    }
    return 0;
}

int leaveSpan(MD_SPANTYPE type, void *, void *userdata)
{
    auto *ctx = static_cast<Ctx *>(userdata);
    QString &h = ctx->top()->html;
    switch (type) {
    case MD_SPAN_EM:
        h += "</i>";
        break;
    case MD_SPAN_STRONG:
        h += "</b>";
        break;
    case MD_SPAN_DEL:
        h += "</s>";
        break;
    case MD_SPAN_U:
        h += "</u>";
        break;
    case MD_SPAN_CODE:
        h += "</span>";
        break;
    case MD_SPAN_A:
        h += "</a>";
        break;
    case MD_SPAN_IMG:
        h += "]</a>";
        break;
    default:
        break;
    }
    return 0;
}

QString inlineHtml(const QString &raw)
{
    // Whitelisted inline tags only, rewritten to a canonical form; anything else is text.
    static const QRegularExpression re(
        QStringLiteral("^<(/?)(u|ins|sub|sup|kbd|mark|br|b|i|s|del|em|strong)\\s*/?>$"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(raw.trimmed());
    if (!m.hasMatch())
        return raw.toHtmlEscaped();
    QString tag = m.captured(2).toLower();
    if (tag == "ins")
        tag = "u";
    if (tag == "del")
        tag = "s";
    if (tag == "em")
        tag = "i";
    if (tag == "strong")
        tag = "b";
    if (tag == "br")
        return QStringLiteral("<br/>");
    if (tag == "kbd")
        return m.captured(1).isEmpty() ? QStringLiteral("<span style=\"font-family:monospace;\">")
                                       : QStringLiteral("</span>");
    if (tag == "mark")
        return m.captured(1).isEmpty()
                   ? QStringLiteral("<span style=\"background-color:rgba(255,213,0,0.25);\">")
                   : QStringLiteral("</span>");
    return QStringLiteral("<%1%2>").arg(m.captured(1), tag);
}

int text(MD_TEXTTYPE type, const MD_CHAR *t, MD_SIZE size, void *userdata)
{
    auto *ctx = static_cast<Ctx *>(userdata);
    Node *n = ctx->top();
    const QString s = QString::fromUtf8(t, int(size));
    if (n->type == MD_BLOCK_CODE) {
        n->code += s;
        return 0;
    }
    switch (type) {
    case MD_TEXT_NULLCHAR:
        n->html += QChar(0xFFFD);
        break;
    case MD_TEXT_BR:
        n->html += "<br/>";
        break;
    case MD_TEXT_SOFTBR:
        n->html += ' ';
        break;
    case MD_TEXT_ENTITY:
        n->html += s;
        break; // e.g. &amp; — valid in rich text
    case MD_TEXT_HTML:
        n->html += (n->type == MD_BLOCK_HTML) ? s.toHtmlEscaped() : inlineHtml(s);
        break;
    default:
        n->html += s.toHtmlEscaped();
        break;
    }
    return 0;
}

QVariantList convertNode(const Node &c);

QVariantList convert(const Node &parent)
{
    QVariantList out;
    for (const auto &c : parent.children)
        out += convertNode(*c);
    return out;
}

QVariantMap convertList(const Node &n)
{
    QVariantList items;
    for (const auto &li : n.children) {
        // Tight lists put text directly in LI; loose lists wrap it in a P.
        QString html = li->html;
        size_t from = 0;
        if (html.trimmed().isEmpty() && !li->children.empty() &&
            li->children.front()->type == MD_BLOCK_P) {
            html = li->children.front()->html;
            from = 1;
        }
        QVariantList blocks; // nested lists, extra paragraphs, code inside the item
        for (size_t i = from; i < li->children.size(); ++i)
            blocks += convertNode(*li->children[i]);
        items.append(QVariantMap{{"html", html}, {"task", li->task}, {"blocks", blocks}});
    }
    return {{"type", "list"}, {"ordered", n.ordered}, {"start", n.start}, {"items", items}};
}

QVariantMap convertTable(const Node &n)
{
    QVariantList align, header, rows;
    for (const auto &section : n.children) {
        for (const auto &tr : section->children) {
            QVariantList cells;
            for (const auto &cell : tr->children) {
                cells.append(cell->html);
                if (section->type == MD_BLOCK_THEAD)
                    align.append(cell->align);
            }
            if (section->type == MD_BLOCK_THEAD)
                header = cells;
            else
                rows.append(QVariant(cells));
        }
    }
    return {{"type", "table"}, {"align", align}, {"header", header}, {"rows", rows}};
}

QVariantList convertNode(const Node &c)
{
    switch (c.type) {
    case MD_BLOCK_P:
    case MD_BLOCK_HTML:
        if (c.html.trimmed().isEmpty())
            return {};
        return {QVariantMap{{"type", "p"}, {"html", c.html}}};
    case MD_BLOCK_H:
        return {QVariantMap{{"type", "h"}, {"level", c.level}, {"html", c.html}}};
    case MD_BLOCK_CODE: {
        QString code = c.code;
        if (code.endsWith(QLatin1Char('\n')))
            code.chop(1);
        return {QVariantMap{{"type", "code"}, {"lang", c.lang}, {"code", code}}};
    }
    case MD_BLOCK_QUOTE:
        return {QVariantMap{{"type", "quote"}, {"blocks", convert(c)}}};
    case MD_BLOCK_UL:
    case MD_BLOCK_OL:
        return {convertList(c)};
    case MD_BLOCK_TABLE:
        return {convertTable(c)};
    case MD_BLOCK_HR:
        return {QVariantMap{{"type", "hr"}}};
    default:
        return convert(c);
    }
}

} // namespace

QVariantList parseMarkdown(const QString &markdown, const MarkdownStyle &style)
{
    Ctx ctx;
    ctx.style = style;
    MD_PARSER parser{};
    parser.abi_version = 0;
    parser.flags = MD_DIALECT_GITHUB | MD_FLAG_NOINDENTEDCODEBLOCKS;
    parser.enter_block = enterBlock;
    parser.leave_block = leaveBlock;
    parser.enter_span = enterSpan;
    parser.leave_span = leaveSpan;
    parser.text = text;
    // A byte order mark (files saved on Windows) would hide the first block's syntax.
    const QByteArray utf8 =
        (markdown.startsWith(QChar(0xFEFF)) ? markdown.mid(1) : markdown).toUtf8();
    md_parse(utf8.constData(), MD_SIZE(utf8.size()), &parser, &ctx);
    return convert(ctx.root);
}

} // namespace skyrix
