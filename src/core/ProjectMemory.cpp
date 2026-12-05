#include "core/ProjectMemory.h"

#include <QDir>
#include <QFile>

#include <algorithm>

namespace skyrix {

QList<MemoryFile> loadProjectMemory(const QString &root, const MemoryLimits &limits)
{
    QList<MemoryFile> out;
    if (root.isEmpty())
        return out;
    const QDir dir(root);
    qint64 budget = limits.total;
    for (const char *name : {"SKYRIX.md", "AGENTS.md", "CLAUDE.md"}) {
        if (budget <= 0)
            break;
        QFile f(dir.filePath(QString::fromLatin1(name)));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const qint64 cap = std::min(limits.perFile, budget);
        QByteArray bytes = f.read(cap + 1);
        const bool cut = bytes.size() > cap;
        if (cut) {
            bytes.truncate(cap);
            // Never end inside a UTF-8 sequence.
            while (!bytes.isEmpty() && (uchar(bytes.back()) & 0xC0U) == 0x80U)
                bytes.chop(1);
            if (!bytes.isEmpty() && uchar(bytes.back()) >= 0xC0U)
                bytes.chop(1);
        }
        const QString content = QString::fromUtf8(bytes).trimmed();
        if (content.isEmpty())
            continue;
        if (std::any_of(out.cbegin(), out.cend(),
                        [&content](const MemoryFile &m) { return m.content == content; }))
            continue;
        out.append({QString::fromLatin1(name), content, cut});
        budget -= bytes.size();
    }
    return out;
}

QString projectMemoryPrompt(const QList<MemoryFile> &files)
{
    if (files.isEmpty())
        return {};
    QString out = QStringLiteral(
        "\n\nProject instructions from the repository. Follow them unless the user says "
        "otherwise:");
    for (const MemoryFile &m : files) {
        out += QStringLiteral("\n\n<project-file name=\"%1\">\n%2%3\n</project-file>")
                   .arg(m.name, m.content,
                        m.cut ? QStringLiteral("\n[… cut at the size limit]") : QString());
    }
    return out;
}

} // namespace skyrix
