#include "core/Mentions.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace skyrix {

namespace {
bool startsMention(const QString &t, qsizetype i)
{
    if (t.at(i) != QLatin1Char('@'))
        return false;
    if (i == 0)
        return true;
    const QChar p = t.at(i - 1);
    return p.isSpace() || QStringLiteral("([{,;\"'").contains(p);
}

QString clean(QString p)
{
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (p.startsWith(QLatin1String("./")))
        p.remove(0, 2);
    while (p.endsWith(QLatin1Char('/')) && p.size() > 1)
        p.chop(1);
    return p;
}

bool safe(const QString &p)
{
    if (p.isEmpty() || QDir::isAbsolutePath(p) || p.contains(QLatin1Char(':')))
        return false;
    for (const QString &seg : p.split(QLatin1Char('/')))
        if (seg == QLatin1String(".."))
            return false;
    return true;
}
} // namespace

QString mentionToken(const QString &path)
{
    bool plain = true;
    for (QChar c : path)
        if (c.isSpace() || c == QLatin1Char('"'))
            plain = false;
    return QLatin1Char('@') + (plain ? path : QLatin1Char('"') + path + QLatin1Char('"'));
}

QList<MentionRef> parseMentions(const QString &text,
                                const std::function<bool(const QString &)> &exists)
{
    static const QRegularExpression lines(QStringLiteral(R"(:(\d+)(?:-(\d+))?$)"));
    QList<MentionRef> out;
    qsizetype i = 0;
    while (i < text.size()) {
        if (!startsMention(text, i)) {
            ++i;
            continue;
        }
        MentionRef m;
        m.start = int(i);
        qsizetype end = i + 1;
        if (end < text.size() && text.at(end) == QLatin1Char('"')) {
            const qsizetype close = text.indexOf(QLatin1Char('"'), end + 1);
            if (close > end + 1) {
                const QString p = clean(text.mid(end + 1, close - end - 1));
                if (safe(p) && exists(p)) {
                    m.path = p;
                    m.quoted = true;
                    m.length = int(close - i + 1);
                    // a range may follow the closing quote
                    const QRegularExpressionMatch r =
                        QRegularExpression(QStringLiteral(R"(^:(\d+)(?:-(\d+))?)"))
                            .match(text.mid(close + 1));
                    if (r.hasMatch()) {
                        m.from = r.captured(1).toInt();
                        m.to = r.captured(2).isEmpty() ? m.from : r.captured(2).toInt();
                        m.length += int(r.capturedLength());
                    }
                    out << m;
                    i = m.start + m.length;
                    continue;
                }
            }
            ++i;
            continue;
        }
        while (end < text.size() && !text.at(end).isSpace())
            ++end;
        QString token = text.mid(i + 1, end - i - 1);
        // Shorten from the right until a path exists: drops punctuation and line ranges.
        bool found = false;
        int from = 0, to = 0, rangeLen = 0;
        while (!token.isEmpty()) {
            const QString p = clean(token);
            if (safe(p) && exists(p)) {
                m.path = p;
                m.from = from;
                m.to = to;
                m.length = int(1 + token.size() + rangeLen);
                found = true;
                break;
            }
            const QRegularExpressionMatch r = lines.match(token);
            if (r.hasMatch() && from == 0) {
                from = r.captured(1).toInt();
                to = r.captured(2).isEmpty() ? from : r.captured(2).toInt();
                rangeLen = int(r.capturedLength());
                token.chop(rangeLen);
                continue;
            }
            from = to = rangeLen = 0;
            if (QStringLiteral(".,;:!?)]}'\"").contains(token.back())) {
                token.chop(1);
                continue;
            }
            break;
        }
        if (found) {
            if (m.to < m.from)
                std::swap(m.from, m.to);
            out << m;
            i = m.start + m.length;
        } else {
            i = end;
        }
    }
    return out;
}

QString MentionAttachment::block() const
{
    auto esc = [](QString s) { return s.replace(QLatin1Char('"'), QStringLiteral("&quot;")); };
    QString attrs = QStringLiteral(" path=\"%1\"").arg(esc(path));
    if (!dir && from > 0)
        attrs += QStringLiteral(" lines=\"%1-%2\"").arg(from).arg(to);
    if (!note.isEmpty())
        attrs += QStringLiteral(" note=\"%1\"").arg(esc(note));
    const QString tag = dir ? QStringLiteral("directory") : QStringLiteral("file");
    return QStringLiteral("<%1%2>\n%3%4</%1>")
        .arg(tag, attrs, content,
             content.endsWith(QLatin1Char('\n')) || content.isEmpty() ? QString()
                                                                      : QStringLiteral("\n"));
}

MentionLimits mentionLimitsFor(qint64 contextWindow)
{
    MentionLimits l;
    if (contextWindow <= 0)
        return l;
    l.total = std::clamp(contextWindow, qint64(8) * 1024, l.total); // ~a quarter at 4 B/token
    l.perFile = std::min(l.perFile, l.total);
    return l;
}

QList<MentionAttachment> buildAttachments(const QString &root, const QString &text,
                                          const MentionLimits &limits)
{
    const QDir rootDir(root);
    const QString canonicalRoot = QFileInfo(root).canonicalFilePath();
    if (canonicalRoot.isEmpty())
        return {};
    auto resolve = [&](const QString &rel) {
        const QFileInfo fi(rootDir.absoluteFilePath(rel));
        const QString canon = fi.canonicalFilePath();
        // Symbolic links out of the project do not count.
        if (canon.isEmpty() ||
            !(canon == canonicalRoot || canon.startsWith(canonicalRoot + QLatin1Char('/'))))
            return QFileInfo();
        return QFileInfo(canon);
    };
    const QList<MentionRef> refs =
        parseMentions(text, [&](const QString &p) { return resolve(p).exists(); });

    QList<MentionAttachment> out;
    QSet<QString> seen;
    qint64 budget = limits.total;
    for (const MentionRef &r : refs) {
        const QString key = r.path + QLatin1Char('|') + QString::number(r.from) + QLatin1Char('-') +
                            QString::number(r.to);
        if (seen.contains(key))
            continue;
        seen.insert(key);
        const QFileInfo fi = resolve(r.path);
        MentionAttachment a;
        a.path = r.path;
        a.dir = fi.isDir();
        a.from = r.from;
        a.to = r.to;
        if (a.dir) {
            const QFileInfoList entries =
                QDir(fi.filePath())
                    .entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
                                   QDir::DirsFirst | QDir::IgnoreCase | QDir::Name);
            int n = 0;
            for (const QFileInfo &e : entries) {
                if (n++ >= limits.dirEntries) {
                    a.note = QObject::tr("listing cut at %n entries", "", int(limits.dirEntries));
                    break;
                }
                a.content +=
                    e.fileName() + (e.isDir() ? QStringLiteral("/\n") : QStringLiteral("\n"));
            }
            out << a;
            continue;
        }
        QFile f(fi.filePath());
        if (budget <= 0) {
            a.note = QObject::tr("not attached (too much attached already); read it with a tool");
            out << a;
            continue;
        }
        if (!f.open(QIODevice::ReadOnly)) {
            a.note = QObject::tr("could not be read");
            out << a;
            continue;
        }
        const QByteArray head = f.peek(8000);
        if (head.contains('\0')) {
            a.note = QObject::tr("binary file, not attached");
            out << a;
            continue;
        }
        const qint64 cap = std::min(limits.perFile, budget);
        if (a.from > 0) {
            QString body;
            int line = 0;
            bool cut = false;
            while (!f.atEnd()) {
                const QByteArray raw = f.readLine();
                ++line;
                if (line < a.from)
                    continue;
                if (line > a.to)
                    break;
                if (body.size() + raw.size() > cap) {
                    cut = true;
                    break;
                }
                body += QString::fromUtf8(raw);
            }
            a.content = body;
            if (cut)
                a.note = QObject::tr("range cut at the size limit");
            else if (line < a.from)
                a.note = QObject::tr("the file has only %n lines", "", int(line));
        } else {
            const QByteArray data = f.read(cap + 1);
            a.content = QString::fromUtf8(data.left(cap));
            if (data.size() > cap)
                a.note = QObject::tr("truncated at %1 KB").arg(cap / 1024);
        }
        budget -= a.content.toUtf8().size();
        out << a;
    }
    return out;
}

} // namespace skyrix
