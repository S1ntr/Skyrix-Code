#include "core/TerminalText.h"

#include <QRegularExpression>

#include "core/VtScreen.h"

namespace skyrix::terminaltext {

LineText lineText(const VtLine &line)
{
    LineText out;
    out.text.reserve(int(line.cells.size()));
    for (int c = 0; c < int(line.cells.size()); ++c) {
        const VtCell &cell = line.cells[size_t(c)];
        if (cell.width == 0)
            continue; // right half of a wide character
        const QString s = QString::fromUcs4(&cell.ch, 1);
        for (int i = 0; i < s.size(); ++i) {
            out.text += s[i];
            out.columns.append(c);
        }
    }
    // Trailing blanks are padding, not output.
    while (!out.text.isEmpty() && out.text.back() == QLatin1Char(' ')) {
        out.text.chop(1);
        out.columns.removeLast();
    }
    return out;
}

QList<Match> find(const VtScreen &screen, const QString &query, int limit)
{
    QList<Match> out;
    if (query.isEmpty())
        return out;
    // Smart case: a capital letter in the query makes it exact.
    const bool exact = query != query.toLower();
    const Qt::CaseSensitivity cs = exact ? Qt::CaseSensitive : Qt::CaseInsensitive;
    for (int l = 0; l < screen.totalLines() && out.size() < limit; ++l) {
        const LineText lt = lineText(screen.line(l));
        qsizetype from = 0;
        while (out.size() < limit) {
            const qsizetype at = lt.text.indexOf(query, from, cs);
            if (at < 0)
                break;
            const int first = lt.columns[at];
            const qsizetype lastUnit = at + query.size() - 1;
            const int last = lt.columns[lastUnit];
            // A wide character at the end covers two cells.
            const VtLine &vl = screen.line(l);
            const int width =
                last < int(vl.cells.size()) && vl.cells[size_t(last)].width == 2 ? 2 : 1;
            out.append({l, first, last - first + width});
            from = at + std::max<qsizetype>(1, query.size());
        }
    }
    return out;
}

QList<Link> links(const QString &text)
{
    QList<Link> out;
    // URLs first; paths inside them are not paths.
    static const QRegularExpression url(QStringLiteral(R"((?:https?|file)://[^\s<>"'`]+)"),
                                        QRegularExpression::CaseInsensitiveOption);
    for (auto it = url.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        QString u = m.captured();
        // Punctuation that ends a sentence or wraps the URL is not part of it, but a
        // closing bracket that has its opening one inside the URL is (wiki links).
        while (!u.isEmpty()) {
            const QChar last = u.back();
            if (QStringLiteral(".,;:!?'\"").contains(last)) {
                u.chop(1);
            } else if ((last == QLatin1Char(')') && u.count(u'(') < u.count(u')')) ||
                       (last == QLatin1Char(']') && u.count(u'[') < u.count(u']'))) {
                u.chop(1);
            } else {
                break;
            }
        }
        out.append({int(m.capturedStart()), int(u.size()), true, u, 0, 0});
    }
    const auto insideUrl = [&out](qsizetype at) {
        for (const Link &l : std::as_const(out))
            if (l.url && at >= l.start && at < l.start + l.length)
                return true;
        return false;
    };

    // Paths: absolute (C:\…, C:/…, /…, ~/…) or relative with a folder (src/a.cpp, ./x,
    // ..\y), or a bare file name with an extension followed by a line number (a.cpp:12).
    // Then an optional :line[:column] or (line[,column]).
    static const QRegularExpression path(QStringLiteral(
        R"((?<![\w/\\.~-])()"
        R"((?:[A-Za-z]:[\\/]|~[\\/]|\.{1,2}[\\/]|/(?=[\w.-]))[\w.@+~-]+(?:[\\/][\w.@+~-]+)*)"
        R"(|[\w@+-][\w.@+~-]*(?:[\\/][\w.@+~-]+)+)"
        R"(|[\w@+-][\w@+~-]*\.[A-Za-z][\w]{0,7}(?=[:(]\d))"
        R"())"
        R"((?::(\d+)(?::(\d+))?|\((\d+)(?:,\s*(\d+))?\))?)"));
    for (auto it = path.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        if (insideUrl(m.capturedStart()))
            continue;
        QString p = m.captured(1);
        // "path." at the end of a sentence.
        while (p.endsWith(QLatin1Char('.')) && m.captured(2).isEmpty() && m.captured(4).isEmpty())
            p.chop(1);
        // Not worth a link: "a/b" fractions of words like "and/or", version-like "1.2/3".
        if (p.size() < 3 || !p.contains(QRegularExpression(QStringLiteral("[A-Za-z]"))))
            continue;
        if (!p.contains(QLatin1Char('.')) && !p.contains(QLatin1Char('/')) &&
            !p.contains(QLatin1Char('\\')))
            continue;
        if (QRegularExpression(QStringLiteral(R"(^\w+/\w+$)")).match(p).hasMatch() &&
            !p.contains(QLatin1Char('.')) && m.captured(2).isEmpty())
            continue; // "and/or", "read/write"
        Link l;
        l.start = int(m.capturedStart(1));
        const bool hasPos = !m.captured(2).isEmpty() || !m.captured(4).isEmpty();
        l.length = hasPos && p == m.captured(1) ? int(m.capturedLength()) : int(p.size());
        l.target = p;
        l.line = (!m.captured(2).isEmpty() ? m.captured(2) : m.captured(4)).toInt();
        l.column = (!m.captured(3).isEmpty() ? m.captured(3) : m.captured(5)).toInt();
        out.append(l);
    }
    std::sort(out.begin(), out.end(),
              [](const Link &a, const Link &b) { return a.start < b.start; });
    return out;
}

} // namespace skyrix::terminaltext
