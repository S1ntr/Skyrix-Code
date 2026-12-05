#include "core/AppHome.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>

namespace skyrix {

namespace {

const char *const kDbName = "skyrix.db";

// Copies `from` (file or folder) to `to`; false on the first failure.
bool copyTree(const QString &from, const QString &to)
{
    const QFileInfo fi(from);
    if (fi.isSymLink())
        return true; // never follow links out of the data folder
    if (fi.isFile()) {
        QFile::remove(to);
        return QFile::copy(from, to);
    }
    if (!QDir().mkpath(to))
        return false;
    const QDir dir(from);
    const auto entries =
        dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QFileInfo &e : entries)
        if (!copyTree(e.filePath(), to + QLatin1Char('/') + e.fileName()))
            return false;
    return true;
}

bool removeTree(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.isDir() && !fi.isSymLink())
        return QDir(path).removeRecursively();
    return QFile::remove(path);
}

// The absolute paths the database stores point into the old folder: account folders,
// attachments in message JSON and in queued messages. Rewritten in every form they appear in.
bool rewritePaths(const QString &dbPath, const QString &oldDir, const QString &newDir)
{
    const QString conn = QStringLiteral("apphome-") + QUuid::createUuid().toString(QUuid::Id128);
    bool ok = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(dbPath);
        if (db.open()) {
            QList<QPair<QString, QString>> forms;
            const QString o = QDir::cleanPath(oldDir), n = QDir::cleanPath(newDir);
            forms.append({o, n});
            const QString on = QDir::toNativeSeparators(o), nn = QDir::toNativeSeparators(n);
            if (on != o) {
                forms.append({on, nn});
                // Inside JSON a backslash is written twice.
                forms.append({QString(on).replace(QLatin1Char('\\'), QStringLiteral("\\\\")),
                              QString(nn).replace(QLatin1Char('\\'), QStringLiteral("\\\\"))});
            }
            static const char *const columns[][2] = {{"agent_accounts", "config_dir"},
                                                     {"messages", "content_json"},
                                                     {"app_settings", "value"}};
            QSqlQuery q(db);
            ok = db.transaction();
            for (const auto &c : columns) {
                // A table an older database does not have yet has nothing to rewrite.
                q.prepare(
                    QStringLiteral("SELECT 1 FROM sqlite_master WHERE type='table' AND name=?"));
                q.addBindValue(QString::fromLatin1(c[0]));
                if (!q.exec() || !q.next())
                    continue;
                for (const auto &f : forms) {
                    q.prepare(QStringLiteral("UPDATE %1 SET %2 = REPLACE(%2, ?, ?)")
                                  .arg(QLatin1String(c[0]), QLatin1String(c[1])));
                    q.addBindValue(f.first);
                    q.addBindValue(f.second);
                    ok = ok && q.exec();
                }
            }
            ok = ok && db.commit();
            if (!ok)
                db.rollback();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(conn);
    return ok;
}

} // namespace

QString appHomeDir() { return QDir::homePath() + QStringLiteral("/.skyrix-code"); }

QString migrateAppHome(const QString &oldDir, const QString &newDir, QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return oldDir;
    };
    const QDir from(oldDir);
    const QString newDb = newDir + QLatin1Char('/') + QLatin1String(kDbName);
    if (QDir::cleanPath(oldDir) == QDir::cleanPath(newDir) || QFileInfo::exists(newDb) ||
        !from.exists(QLatin1String(kDbName)))
        return newDir;

    // A database another Skyrix has open cannot be renamed on Windows: leave everything as is.
    const QString oldDb = from.filePath(QLatin1String(kDbName));
    const QString probe = oldDb + QStringLiteral(".moving");
    if (!QFile::rename(oldDb, probe))
        return fail(QStringLiteral("the database is in use"));
    QFile::rename(probe, oldDb);

    if (!QDir().mkpath(newDir))
        return fail(QStringLiteral("cannot create ") + newDir);
    const auto entries =
        from.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    QStringList copied;
    for (const QFileInfo &e : entries) {
        if (e.fileName() == QLatin1String("cache"))
            continue; // Qt's own caches, rebuilt on demand
        const QString target = newDir + QLatin1Char('/') + e.fileName();
        if (QFileInfo::exists(target) && e.isDir())
            continue; // a folder the user already keeps here (skills/ and the like) wins
        if (!copyTree(e.filePath(), target)) {
            // Undo: the new folder gets back exactly what it had.
            for (const QString &c : copied)
                removeTree(newDir + QLatin1Char('/') + c);
            removeTree(target);
            return fail(QStringLiteral("cannot copy ") + e.fileName());
        }
        copied.append(e.fileName());
    }
    if (!rewritePaths(newDb, oldDir, newDir)) {
        for (const QString &c : copied)
            removeTree(newDir + QLatin1Char('/') + c);
        return fail(QStringLiteral("cannot update the paths in the database"));
    }
    for (const QString &c : copied)
        removeTree(from.filePath(c));
    return newDir;
}

} // namespace skyrix
