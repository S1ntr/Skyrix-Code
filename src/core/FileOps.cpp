#include "core/FileOps.h"

#include "core/Tr.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

namespace skyrix {

namespace {
QString tr(const char *s) { return trIn({"skyrix::FileOps", "skyrix"}, s); }
} // namespace

FileOps::FileOps(QString root) : m_root(QDir::cleanPath(std::move(root))) {}

QString FileOps::absolute(const QString &relativePath) const
{
    return QDir::cleanPath(QDir(m_root).absoluteFilePath(relativePath));
}

QString FileOps::relative(const QString &absolutePath) const
{
    return QDir(m_root).relativeFilePath(absolutePath);
}

bool FileOps::inside(const QString &absolutePath) const
{
    if (m_root.isEmpty())
        return false;
    const QString rel = relative(QDir::cleanPath(absolutePath));
    return !rel.startsWith(QLatin1String("..")) && !QDir::isAbsolutePath(rel);
}

bool FileOps::validName(const QString &name)
{
    const QString n = name.trimmed();
    if (n.isEmpty() || n == QLatin1String(".") || n == QLatin1String(".."))
        return false;
    static const QString bad = QStringLiteral("/\\:*?\"<>|");
    for (QChar c : n)
        if (bad.contains(c) || c.unicode() < 32)
            return false;
    return true;
}

QString FileOps::freeName(const QString &folder, const QString &name)
{
    if (!QFileInfo::exists(QDir(folder).filePath(name)))
        return name;
    const QFileInfo fi(name);
    // Keep the extension of files ("a.tar.gz" keeps ".gz"; good enough).
    const bool hasExt = !fi.suffix().isEmpty() && !fi.completeBaseName().isEmpty() &&
                        !QFileInfo(QDir(folder).filePath(name)).isDir();
    const QString base = hasExt ? fi.completeBaseName() : name;
    const QString ext = hasExt ? QLatin1Char('.') + fi.suffix() : QString();
    for (int i = 1;; ++i) {
        const QString candidate =
            base + (i == 1 ? QStringLiteral(" copy") : QStringLiteral(" copy %1").arg(i)) + ext;
        if (!QFileInfo::exists(QDir(folder).filePath(candidate)))
            return candidate;
    }
}

bool FileOps::copyRecursively(const QString &from, const QString &to)
{
    const QFileInfo fi(from);
    if (fi.isSymLink())
        return QFile::link(fi.symLinkTarget(), to);
    if (!fi.isDir())
        return QFile::copy(from, to);
    if (!QDir().mkpath(to))
        return false;
    const QDir src(from);
    for (const QFileInfo &child :
         src.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System))
        if (!copyRecursively(child.filePath(), QDir(to).filePath(child.fileName())))
            return false;
    return true;
}

FileOps::Result FileOps::createFile(const QString &folder, const QString &name) const
{
    const QString dir = absolute(folder);
    if (!validName(name))
        return {{}, tr("That name cannot be used.")};
    const QString target = QDir(dir).filePath(name.trimmed());
    if (!inside(target))
        return {{}, tr("Only files inside the project can be created.")};
    if (QFileInfo::exists(target))
        return {{}, tr("“%1” already exists.").arg(name.trimmed())};
    QDir().mkpath(QFileInfo(target).absolutePath());
    QFile f(target);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return {{}, f.errorString()};
    return {{relative(target)}, {}, {{Change::Created, {}, relative(target)}}};
}

FileOps::Result FileOps::createFolder(const QString &folder, const QString &name) const
{
    const QString dir = absolute(folder);
    if (!validName(name))
        return {{}, tr("That name cannot be used.")};
    const QString target = QDir(dir).filePath(name.trimmed());
    if (!inside(target))
        return {{}, tr("Only folders inside the project can be created.")};
    if (QFileInfo::exists(target))
        return {{}, tr("“%1” already exists.").arg(name.trimmed())};
    if (!QDir().mkpath(target))
        return {{}, tr("The folder could not be created.")};
    return {{relative(target)}, {}, {{Change::Created, {}, relative(target)}}};
}

FileOps::Result FileOps::rename(const QString &path, const QString &newName) const
{
    const QString from = absolute(path);
    if (!inside(from) || from == m_root)
        return {{}, tr("This item cannot be renamed.")};
    if (!validName(newName))
        return {{}, tr("That name cannot be used.")};
    const QString to = QFileInfo(from).dir().filePath(newName.trimmed());
    if (to == from)
        return {{path}, {}};
    // A case-only rename on a case-insensitive disk is the same file: allowed.
    if (QFileInfo::exists(to) && QString::compare(to, from, Qt::CaseInsensitive) != 0)
        return {{}, tr("“%1” already exists.").arg(newName.trimmed())};
    if (!QDir().rename(from, to))
        return {{}, tr("“%1” could not be renamed.").arg(QFileInfo(from).fileName())};
    return {{relative(to)}, {}, {{Change::Moved, relative(from), relative(to)}}};
}

FileOps::Result FileOps::copy(const QStringList &paths, const QString &folder) const
{
    QStringList abs;
    for (const QString &p : paths) {
        const QString a = absolute(p);
        if (!inside(a))
            return {{}, tr("Only items inside the project can be copied here.")};
        abs << a;
    }
    return import(abs, folder);
}

FileOps::Result FileOps::import(const QStringList &absolutePaths, const QString &folder) const
{
    const QString dir = absolute(folder);
    if (!inside(dir) && dir != m_root)
        return {{}, tr("Items can only be copied into the project.")};
    Result r;
    for (const QString &p : absolutePaths) {
        const QString from = QDir::cleanPath(p);
        if (!QFileInfo::exists(from))
            continue;
        // A folder cannot go into itself.
        if (QFileInfo(from).isDir() && (dir == from || dir.startsWith(from + QLatin1Char('/'))))
            return {r.paths, tr("A folder cannot be copied into itself."), r.changes};
        const QString to = QDir(dir).filePath(freeName(dir, QFileInfo(from).fileName()));
        if (!copyRecursively(from, to))
            return {r.paths, tr("“%1” could not be copied.").arg(QFileInfo(from).fileName()),
                    r.changes};
        r.paths << relative(to);
        r.changes.append({Change::Created, {}, relative(to)});
    }
    return r;
}

FileOps::Result FileOps::move(const QStringList &paths, const QString &folder) const
{
    const QString dir = absolute(folder);
    if (!inside(dir) && dir != m_root)
        return {{}, tr("Items can only be moved inside the project.")};
    Result r;
    for (const QString &p : paths) {
        const QString from = absolute(p);
        if (!inside(from) || from == m_root)
            return {r.paths, tr("Only items inside the project can be moved."), r.changes};
        if (QFileInfo(from).absolutePath() == dir) {
            r.paths << relative(from); // already there
            continue;
        }
        if (QFileInfo(from).isDir() && (dir == from || dir.startsWith(from + QLatin1Char('/'))))
            return {r.paths, tr("A folder cannot be moved into itself."), r.changes};
        const QString name = QFileInfo(from).fileName();
        const QString to = QDir(dir).filePath(name);
        if (QFileInfo::exists(to))
            return {r.paths, tr("“%1” already exists there.").arg(name), r.changes};
        if (!QDir().rename(from, to)) {
            // Another volume: copy, then remove the original.
            if (!copyRecursively(from, to))
                return {r.paths, tr("“%1” could not be moved.").arg(name), r.changes};
            QFileInfo(from).isDir() ? QDir(from).removeRecursively() : QFile::remove(from);
        }
        r.paths << relative(to);
        r.changes.append({Change::Moved, relative(from), relative(to)});
    }
    return r;
}

FileOps::Result FileOps::duplicate(const QString &path) const
{
    const QString from = absolute(path);
    if (!inside(from) || from == m_root)
        return {{}, tr("This item cannot be duplicated.")};
    return copy({path}, relative(QFileInfo(from).absolutePath()));
}

FileOps::Result FileOps::remove(const QStringList &paths) const
{
    Result r;
    for (const QString &p : paths) {
        const QString a = absolute(p);
        if (!inside(a) || a == m_root)
            return {r.paths, tr("Only items inside the project can be deleted."), r.changes};
        if (!QFileInfo::exists(a) && !QFileInfo(a).isSymLink())
            continue;
        QString inTrash;
        if (QFile::moveToTrash(a, &inTrash)) {
            if (!inTrash.isEmpty())
                r.changes.append({Change::Trashed, relative(a), inTrash});
        } else {
            const bool gone = QFileInfo(a).isDir() ? QDir(a).removeRecursively() : QFile::remove(a);
            if (!gone)
                return {r.paths, tr("“%1” could not be deleted.").arg(QFileInfo(a).fileName()),
                        r.changes};
        }
        r.paths << p;
    }
    return r;
}

FileOps::Result FileOps::undo(const QList<Change> &changes) const
{
    Result r;
    for (auto it = changes.crbegin(); it != changes.crend(); ++it) {
        switch (it->kind) {
        case Change::Created: {
            const QString a = absolute(it->to);
            if (!QFileInfo::exists(a))
                break; // already gone
            if (!QFile::moveToTrash(a)) {
                const bool gone =
                    QFileInfo(a).isDir() ? QDir(a).removeRecursively() : QFile::remove(a);
                if (!gone)
                    return {
                        r.paths, tr("“%1” could not be removed.").arg(QFileInfo(a).fileName()), {}};
            }
            break;
        }
        case Change::Moved:
        case Change::Trashed: {
            const QString source = it->kind == Change::Moved ? absolute(it->to) : it->to;
            const QString target = absolute(it->from);
            if (!QFileInfo::exists(source) && !QFileInfo(source).isSymLink())
                return {
                    r.paths, tr("“%1” is no longer there.").arg(QFileInfo(target).fileName()), {}};
            if (QFileInfo::exists(target))
                return {r.paths, tr("“%1” already exists.").arg(QFileInfo(target).fileName()), {}};
            QDir().mkpath(QFileInfo(target).absolutePath());
            if (!QDir().rename(source, target)) {
                if (!copyRecursively(source, target))
                    return {r.paths,
                            tr("“%1” could not be restored.").arg(QFileInfo(target).fileName()),
                            {}};
                QFileInfo(source).isDir() ? QDir(source).removeRecursively()
                                          : QFile::remove(source);
            }
            r.paths << it->from;
            break;
        }
        }
    }
    return r;
}

} // namespace skyrix
