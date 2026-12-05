#include "core/GitInfo.h"

#include <QRegularExpression>

namespace skyrix {

namespace {

QList<QByteArray> splitZ(const QByteArray &data)
{
    QList<QByteArray> out = data.split('\0');
    while (!out.isEmpty() && out.last().isEmpty())
        out.removeLast();
    return out;
}

} // namespace

GitSummary parseGitStatus(const QByteArray &porcelainZ)
{
    GitSummary s;
    const QList<QByteArray> entries = splitZ(porcelainZ);
    for (qsizetype i = 0; i < entries.size(); ++i) {
        const QString e = QString::fromUtf8(entries[i]);
        if (e.startsWith(QLatin1String("## "))) {
            s.isRepo = true;
            // "## main...origin/main [ahead 2, behind 1]" / "## No commits yet on main" /
            // "## HEAD (no branch)"
            QString head = e.mid(3);
            static const QRegularExpression track(QStringLiteral("\\s\\[(.*)\\]$"));
            if (const auto m = track.match(head); m.hasMatch()) {
                for (const QString &part : m.captured(1).split(QStringLiteral(", "))) {
                    if (part.startsWith(QLatin1String("ahead ")))
                        s.ahead = part.mid(6).toInt();
                    else if (part.startsWith(QLatin1String("behind ")))
                        s.behind = part.mid(7).toInt();
                }
                head = head.left(m.capturedStart());
            }
            if (head.startsWith(QLatin1String("No commits yet on ")))
                head = head.mid(18);
            if (head.startsWith(QLatin1String("HEAD (no branch)"))) {
                s.branch.clear();
            } else if (const qsizetype dots = head.indexOf(QLatin1String("...")); dots >= 0) {
                s.branch = head.left(dots);
                s.upstream = head.mid(dots + 3);
            } else {
                s.branch = head;
            }
            continue;
        }
        if (e.size() < 4)
            continue;
        s.isRepo = true;
        const QChar x = e.at(0), y = e.at(1);
        GitFileChange f;
        f.path = e.mid(3);
        if (x == QLatin1Char('?')) {
            f.status = QStringLiteral("?");
        } else if (x == QLatin1Char('U') || y == QLatin1Char('U') ||
                   (x == QLatin1Char('A') && y == QLatin1Char('A')) ||
                   (x == QLatin1Char('D') && y == QLatin1Char('D'))) {
            f.status = QStringLiteral("U");
        } else {
            const QChar c = x != QLatin1Char(' ') ? x : y;
            f.status = QString(c == QLatin1Char('C') ? QLatin1Char('A') : c);
            f.staged = x != QLatin1Char(' ');
        }
        // A rename or copy is followed by its original path.
        if ((x == QLatin1Char('R') || x == QLatin1Char('C')) && i + 1 < entries.size())
            ++i;
        s.files.append(f);
    }
    return s;
}

void applyNumstat(GitSummary &summary, const QByteArray &numstatZ)
{
    // "added<TAB>removed<TAB>path" NUL, or for a rename "a<TAB>r<TAB>" NUL old NUL new NUL.
    const QList<QByteArray> parts = splitZ(numstatZ);
    for (qsizetype i = 0; i < parts.size(); ++i) {
        const QList<QByteArray> cols = parts[i].split('\t');
        if (cols.size() < 3)
            continue;
        QString path = QString::fromUtf8(cols[2]);
        if (path.isEmpty() && i + 2 < parts.size()) { // rename: the new path comes second
            path = QString::fromUtf8(parts[i + 2]);
            i += 2;
        }
        const bool binary = cols[0] == "-";
        for (GitFileChange &f : summary.files)
            if (f.path == path) {
                f.added = binary ? -1 : cols[0].toInt();
                f.removed = binary ? -1 : cols[1].toInt();
            }
    }
    summary.added = summary.removed = 0;
    for (const GitFileChange &f : summary.files) {
        summary.added += std::max(0, f.added);
        summary.removed += std::max(0, f.removed);
    }
}

QString describeGitSummary(const GitSummary &s)
{
    if (!s.isRepo)
        return QStringLiteral("Not a git repository.");
    QString out = QStringLiteral("Branch: %1")
                      .arg(s.branch.isEmpty() ? QStringLiteral("(detached)") : s.branch);
    if (!s.upstream.isEmpty())
        out += QStringLiteral(" (tracks %1, ahead %2, behind %3)")
                   .arg(s.upstream)
                   .arg(s.ahead)
                   .arg(s.behind);
    if (s.files.isEmpty())
        return out + QStringLiteral("\nWorking tree clean.");
    out += QStringLiteral("\n%1 changed file(s), +%2 -%3:")
               .arg(s.files.size())
               .arg(s.added)
               .arg(s.removed);
    for (const GitFileChange &f : s.files) {
        out += QStringLiteral("\n%1 %2").arg(f.status, f.path);
        if (f.added >= 0)
            out += QStringLiteral("  +%1 -%2").arg(f.added).arg(f.removed);
        if (f.staged)
            out += QStringLiteral("  (staged)");
    }
    return out;
}

} // namespace skyrix
