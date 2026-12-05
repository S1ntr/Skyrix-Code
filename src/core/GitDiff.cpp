#include "core/GitDiff.h"

#include <QRegularExpression>

namespace skyrix {

namespace {

// git quotes a path with unusual characters C-style: "a/sp\303\251cial \"x\"".
QString unquote(QByteArray s)
{
    if (s.size() < 2 || !s.startsWith('"') || !s.endsWith('"'))
        return QString::fromUtf8(s);
    s = s.mid(1, s.size() - 2);
    QByteArray out;
    out.reserve(s.size());
    for (qsizetype i = 0; i < s.size(); ++i) {
        const char c = s.at(i);
        if (c != '\\' || i + 1 >= s.size()) {
            out.append(c);
            continue;
        }
        const char e = s.at(++i);
        if (e >= '0' && e <= '7' && i + 2 < s.size()) {
            out.append(char(((e - '0') << 6) | ((s.at(i + 1) - '0') << 3) | (s.at(i + 2) - '0')));
            i += 2;
            continue;
        }
        switch (e) {
        case 'n':
            out.append('\n');
            break;
        case 't':
            out.append('\t');
            break;
        case 'r':
            out.append('\r');
            break;
        case 'a':
            out.append('\a');
            break;
        case 'b':
            out.append('\b');
            break;
        case 'f':
            out.append('\f');
            break;
        case 'v':
            out.append('\v');
            break;
        default:
            out.append(e);
            break; // \\ and \"
        }
    }
    return QString::fromUtf8(out);
}

// The path after "--- " / "+++ " without its "a/" / "b/" prefix ("" for /dev/null).
QString sidePath(const QByteArray &rest)
{
    QByteArray p = rest;
    if (p.endsWith('\t')) // git marks names with spaces by a trailing tab
        p.chop(1);
    if (p == "/dev/null")
        return {};
    QString s = unquote(p);
    if (s.startsWith(QLatin1String("a/")) || s.startsWith(QLatin1String("b/")))
        s = s.mid(2);
    return s;
}

// "diff --git a/P b/P": both halves are the same path when nothing was renamed.
QString headerPath(const QByteArray &rest)
{
    if (rest.startsWith('"')) {
        const qsizetype end = rest.indexOf("\" ", 1);
        if (end > 0) {
            const QString a = unquote(rest.left(end + 1));
            return a.startsWith(QLatin1String("a/")) ? a.mid(2) : a;
        }
    }
    const qsizetype len = (rest.size() - 5) / 2; // "a/" + P + " b/" + P
    if (len > 0 && rest.size() == 2 * len + 5)
        return QString::fromUtf8(rest.mid(2, len));
    return QString::fromUtf8(rest);
}

} // namespace

QList<GitDiffFile> parseGitDiff(const QByteArray &diff)
{
    static const QRegularExpression hunkRe(
        QStringLiteral(R"(^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@ ?(.*)$)"));
    QList<GitDiffFile> files;
    GitDiffFile *file = nullptr;
    GitDiffHunk *hunk = nullptr;
    int oldNo = 0, newNo = 0;
    int oldLeft = 0, newLeft = 0; // lines the current hunk still has on each side

    qsizetype pos = 0;
    while (pos < diff.size()) {
        qsizetype end = diff.indexOf('\n', pos);
        if (end < 0)
            end = diff.size();
        QByteArray line = diff.mid(pos, end - pos);
        pos = end + 1;
        if (line.endsWith('\r'))
            line.chop(1);

        if (hunk && (oldLeft > 0 || newLeft > 0) && !line.isEmpty() &&
            (line.at(0) == ' ' || line.at(0) == '+' || line.at(0) == '-')) {
            GitDiffLine l;
            l.sign = line.at(0);
            l.text = QString::fromUtf8(line.mid(1));
            if (l.sign != '+') {
                l.oldNo = oldNo++;
                --oldLeft;
            }
            if (l.sign != '-') {
                l.newNo = newNo++;
                --newLeft;
            }
            if (l.sign == '+')
                ++file->added;
            else if (l.sign == '-')
                ++file->removed;
            hunk->lines.append(l);
            continue;
        }
        if (hunk && (oldLeft > 0 || newLeft > 0) && line.isEmpty()) {
            // An empty context line whose leading space was lost (some tools trim it).
            hunk->lines.append({' ', {}, oldNo++, newNo++});
            --oldLeft;
            --newLeft;
            continue;
        }
        if (line.startsWith("\\ ")) // "\ No newline at end of file"
            continue;

        if (line.startsWith("diff --git ")) {
            files.emplace_back();
            file = &files.last();
            hunk = nullptr;
            file->status = QStringLiteral("M");
            file->path = headerPath(line.mid(11));
            continue;
        }
        if (!file)
            continue;
        if (line.startsWith("@@ ")) {
            const QRegularExpressionMatch m = hunkRe.match(QString::fromUtf8(line));
            if (!m.hasMatch())
                continue;
            file->hunks.emplace_back();
            hunk = &file->hunks.last();
            hunk->oldStart = m.captured(1).toInt();
            hunk->oldCount = m.captured(2).isEmpty() ? 1 : m.captured(2).toInt();
            hunk->newStart = m.captured(3).toInt();
            hunk->newCount = m.captured(4).isEmpty() ? 1 : m.captured(4).toInt();
            hunk->section = m.captured(5).trimmed();
            // An empty side starts at the line before ("-0,0"): numbering starts after it.
            oldNo = hunk->oldCount == 0 ? hunk->oldStart + 1 : hunk->oldStart;
            newNo = hunk->newCount == 0 ? hunk->newStart + 1 : hunk->newStart;
            oldLeft = hunk->oldCount;
            newLeft = hunk->newCount;
            continue;
        }
        if (line.startsWith("--- ")) {
            if (const QString p = sidePath(line.mid(4));
                !p.isEmpty() && file->oldPath.isEmpty() && file->status != QLatin1String("R"))
                file->path = p;
            continue;
        }
        if (line.startsWith("+++ ")) {
            if (const QString p = sidePath(line.mid(4)); !p.isEmpty())
                file->path = p;
            continue;
        }
        if (line.startsWith("new file mode")) {
            file->status = QStringLiteral("A");
        } else if (line.startsWith("deleted file mode")) {
            file->status = QStringLiteral("D");
        } else if (line.startsWith("rename from ") || line.startsWith("copy from ")) {
            file->status = QStringLiteral("R");
            file->oldPath = unquote(line.mid(line.indexOf("from ") + 5));
        } else if (line.startsWith("rename to ") || line.startsWith("copy to ")) {
            file->path = unquote(line.mid(line.indexOf("to ") + 3));
        } else if (line.startsWith("Binary files ") || line.startsWith("GIT binary patch")) {
            file->binary = true;
        }
    }
    return files;
}

GitDiffFile untrackedFileDiff(const QString &path, const QString &text, bool binary)
{
    GitDiffFile f;
    f.path = path;
    f.status = QStringLiteral("?");
    f.binary = binary;
    if (binary || text.isEmpty())
        return f;
    QStringList lines = text.split(QLatin1Char('\n'));
    if (lines.size() > 1 && lines.last().isEmpty())
        lines.removeLast(); // the final newline ends the last line, it is not a line
    GitDiffHunk h;
    h.oldStart = 0;
    h.newStart = 1;
    h.newCount = int(lines.size());
    int n = 1;
    for (QString &l : lines) {
        if (l.endsWith(QLatin1Char('\r')))
            l.chop(1);
        h.lines.append({'+', l, 0, n++});
    }
    f.added = int(h.lines.size());
    f.hunks.append(h);
    return f;
}

} // namespace skyrix
