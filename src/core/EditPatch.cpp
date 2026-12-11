#include "core/EditPatch.h"

#include <QRegularExpression>

#include "core/TextDiff.h"

namespace skyrix {

namespace {

// Builds a patch region by region and stops at kMaxPatchLines lines in all.
class PatchBuilder {
public:
    void begin(int oldStart, int newStart, const QString &file = {}, bool approx = false)
    {
        flush();
        m_hunk = QJsonObject{{"oldStart", oldStart}, {"newStart", newStart}};
        if (!file.isEmpty())
            m_hunk.insert("file", file);
        if (approx)
            m_hunk.insert("approx", true);
        m_lines = {};
        m_open = true;
    }
    void line(QChar kind, const QString &text)
    {
        if (!m_open)
            begin(1, 1, {}, true);
        if (m_total >= kMaxPatchLines) {
            ++m_more;
            return;
        }
        QString t = text;
        if (t.endsWith(QLatin1Char('\n')))
            t.chop(1);
        if (t.endsWith(QLatin1Char('\r')))
            t.chop(1);
        m_lines.append(kind + t);
        ++m_total;
    }
    QJsonArray finish()
    {
        flush();
        if (m_more > 0 && !m_patch.isEmpty()) {
            QJsonObject last = m_patch.last().toObject();
            last.insert("more", m_more);
            m_patch.replace(m_patch.size() - 1, last);
        }
        return m_patch;
    }

private:
    void flush()
    {
        if (m_open && !m_lines.isEmpty()) {
            m_hunk.insert("lines", m_lines);
            m_patch.append(m_hunk);
        }
        m_open = false;
    }
    QJsonArray m_patch;
    QJsonObject m_hunk;
    QJsonArray m_lines;
    bool m_open = false;
    int m_total = 0;
    int m_more = 0;
};

void addEdit(PatchBuilder &b, const QString &before, const QString &after, int context, bool approx,
             const QString &file = {})
{
    for (const DiffHunk &h : diffHunks(before, after, context)) {
        // 1-based; a region with no old (new) lines starts after the line before it.
        b.begin(h.oldCount > 0 ? h.oldStart + 1 : h.oldStart,
                h.newCount > 0 ? h.newStart + 1 : h.newStart, file, approx);
        for (const QString &d : h.display)
            b.line(d.isEmpty() ? QLatin1Char(' ') : d.at(0), d.mid(2));
    }
}

QJsonArray capped(const QJsonArray &patch)
{
    PatchBuilder b;
    for (const auto &v : patch) {
        const QJsonObject h = v.toObject();
        b.begin(h.value("oldStart").toInt(), h.value("newStart").toInt(),
                h.value("file").toString(), h.value("approx").toBool());
        for (const auto &l : h.value("lines").toArray()) {
            const QString s = l.toString();
            b.line(s.isEmpty() ? QLatin1Char(' ') : s.at(0), s.mid(1));
        }
    }
    return b.finish();
}

} // namespace

QJsonArray editPatch(const QString &before, const QString &after, int context)
{
    PatchBuilder b;
    addEdit(b, before, after, context, false);
    return b.finish();
}

QJsonArray patchFromUnifiedDiff(const QString &diff)
{
    static const QRegularExpression header(QStringLiteral("^@@ -(\\d+)(?:,\\d+)? \\+(\\d+)"));
    PatchBuilder b;
    QString file;
    bool inHunk = false;
    for (const QString &raw : diff.split(QLatin1Char('\n'))) {
        QString l = raw;
        if (l.endsWith(QLatin1Char('\r')))
            l.chop(1);
        if (l.startsWith(QLatin1String("+++ "))) {
            file = l.mid(4).trimmed();
            if (file.startsWith(QLatin1String("b/")))
                file = file.mid(2);
            inHunk = false;
            continue;
        }
        if (l.startsWith(QLatin1String("--- ")) || l.startsWith(QLatin1String("diff ")) ||
            l.startsWith(QLatin1String("index "))) {
            inHunk = false;
            continue;
        }
        if (const QRegularExpressionMatch m = header.match(l); m.hasMatch()) {
            b.begin(m.captured(1).toInt(), m.captured(2).toInt(), file);
            inHunk = true;
            continue;
        }
        if (!inHunk || l.startsWith(QLatin1Char('\\'))) // "\ No newline at end of file"
            continue;
        if (l.isEmpty())
            b.line(QLatin1Char(' '), {});
        else if (l.at(0) == QLatin1Char('+') || l.at(0) == QLatin1Char('-') ||
                 l.at(0) == QLatin1Char(' '))
            b.line(l.at(0), l.mid(1));
    }
    return b.finish();
}

QJsonObject reportedEdit(const QJsonObject &r)
{
    if (!r.contains("structuredPatch") && r.value("type").toString().isEmpty())
        return {};
    return {{"type", r.value("type")},
            {"structuredPatch", capped(r.value("structuredPatch").toArray())}};
}

QJsonArray cliEditPatch(const QString &name, const QJsonObject &input, const QJsonObject &reported)
{
    const QString n = name.toLower().remove(QLatin1Char('_'));
    // Codex and ACP agents: the patch came with the call.
    if (input.value("patch").isArray())
        return capped(input.value("patch").toArray());
    const QJsonArray structured = reported.value("structuredPatch").toArray();
    if (n == QLatin1String("write") || n == QLatin1String("writefile")) {
        if (!structured.isEmpty())
            return capped(structured); // it replaced a file: what changed in it
        if (reported.value("type").toString() == QLatin1String("update"))
            return {}; // rewritten with the same text
        return editPatch(QString(), input.value("content").toString(), 0); // a new file
    }
    if (n == QLatin1String("edit") || n == QLatin1String("editfile") ||
        n == QLatin1String("multiedit")) {
        if (!structured.isEmpty())
            return capped(structured);
        // Not reported (stored before it was): the edited text alone, numbered within it.
        PatchBuilder b;
        if (n != QLatin1String("multiedit")) {
            addEdit(b, input.value("old_string").toString(), input.value("new_string").toString(),
                    3, true);
        } else {
            for (const auto &e : input.value("edits").toArray())
                addEdit(b, e.toObject().value("old_string").toString(),
                        e.toObject().value("new_string").toString(), 3, true);
        }
        return b.finish();
    }
    if (n == QLatin1String("applypatch")) {
        const QString diff = input.value("diff").toString();
        if (diff.contains(QLatin1String("\n@@")) || diff.startsWith(QLatin1String("@@")))
            return patchFromUnifiedDiff(diff);
        // "-old" / "+new" lines without numbers.
        PatchBuilder b;
        for (const QString &l : diff.split(QLatin1Char('\n')))
            if (!l.isEmpty())
                b.line(l.at(0) == QLatin1Char('+') || l.at(0) == QLatin1Char('-')
                           ? l.at(0)
                           : QLatin1Char(' '),
                       l.at(0) == QLatin1Char('+') || l.at(0) == QLatin1Char('-') ? l.mid(1) : l);
        return b.finish();
    }
    return {};
}

QList<PatchRow> patchRows(const QJsonArray &patch)
{
    QList<PatchRow> rows;
    QString file;
    bool several = false;
    for (const auto &v : patch)
        if (const QString f = v.toObject().value("file").toString(); !f.isEmpty()) {
            if (!file.isEmpty() && f != file)
                several = true;
            file = f;
        }
    file.clear();
    int lastOld = -1;
    for (const auto &v : patch) {
        const QJsonObject h = v.toObject();
        const bool approx = h.value("approx").toBool();
        int oldNo = h.value("oldStart").toInt();
        int newNo = h.value("newStart").toInt();
        const QString f = h.value("file").toString();
        if (several && f != file) {
            rows.append({PatchRow::File, 0, 0, f});
            file = f;
            lastOld = -1;
        } else if (lastOld >= 0 && (approx || oldNo > lastOld + 1 || oldNo <= lastOld)) {
            rows.append({PatchRow::Gap, 0, 0, {}}); // lines in between are not shown
        }
        for (const auto &l : h.value("lines").toArray()) {
            const QString s = l.toString();
            const QChar k = s.isEmpty() ? QLatin1Char(' ') : s.at(0);
            PatchRow r;
            r.text = s.mid(1);
            if (k == QLatin1Char('+')) {
                r.kind = PatchRow::Added;
                r.newLine = approx ? 0 : newNo;
                ++newNo;
            } else if (k == QLatin1Char('-')) {
                r.kind = PatchRow::Removed;
                r.oldLine = approx ? 0 : oldNo;
                ++oldNo;
            } else {
                r.kind = PatchRow::Context;
                r.oldLine = approx ? 0 : oldNo;
                r.newLine = approx ? 0 : newNo;
                ++oldNo;
                ++newNo;
            }
            rows.append(r);
        }
        lastOld = oldNo - 1;
        if (const int more = h.value("more").toInt(); more > 0)
            rows.append({PatchRow::Gap, 0, 0, QString::number(more)});
    }
    return rows;
}

} // namespace skyrix
