#include "core/CheckpointStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>

namespace skyrix {

namespace {
constexpr qint64 kMaxSnapshotBytes = 10 * 1024 * 1024;
}

CheckpointStore::CheckpointStore(QString connectionName) : m_conn(std::move(connectionName)) {}

bool CheckpointStore::snapshot(const QString &sessionId, int turnSeq, const QString &absPath)
{
    const QFileInfo fi(absPath);
    if (fi.isDir() || fi.size() > kMaxSnapshotBytes)
        return false;
    QByteArray content;
    const bool existed = fi.exists();
    if (existed) {
        QFile f(absPath);
        if (!f.open(QIODevice::ReadOnly))
            return false;
        content = f.readAll();
    }
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("INSERT OR IGNORE INTO file_snapshots(session_id, turn_seq, path, "
                             "existed, content, created_at)"
                             " VALUES(?, ?, ?, ?, ?, ?)"));
    q.addBindValue(sessionId);
    q.addBindValue(turnSeq);
    q.addBindValue(absPath);
    q.addBindValue(existed ? 1 : 0);
    q.addBindValue(content);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    return q.exec();
}

QList<CheckpointStore::Snapshot> CheckpointStore::turn(const QString &sessionId, int turnSeq) const
{
    QList<Snapshot> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT path, existed, content FROM file_snapshots"
                             " WHERE session_id = ? AND turn_seq = ? ORDER BY id"));
    q.addBindValue(sessionId);
    q.addBindValue(turnSeq);
    q.exec();
    while (q.next())
        out.append({q.value(0).toString(), q.value(1).toBool(), q.value(2).toByteArray(), turnSeq});
    return out;
}

QList<int> CheckpointStore::turnsWithChanges(const QString &sessionId) const
{
    QList<int> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral(
        "SELECT DISTINCT turn_seq FROM file_snapshots WHERE session_id = ? ORDER BY turn_seq"));
    q.addBindValue(sessionId);
    q.exec();
    while (q.next())
        out.append(q.value(0).toInt());
    return out;
}

bool CheckpointStore::writeState(const QString &absPath, bool existed, const QByteArray &content)
{
    if (!existed)
        return !QFileInfo::exists(absPath) || QFile::remove(absPath);
    QDir().mkpath(QFileInfo(absPath).absolutePath());
    QSaveFile f(absPath);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(content);
    return f.commit();
}

QStringList CheckpointStore::rewind(const QString &sessionId, int fromTurnSeq)
{
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    QSqlQuery q(db);
    // The earliest snapshot per path among the rewound turns is the state to restore.
    q.prepare(QStringLiteral("SELECT path, existed, content FROM file_snapshots"
                             " WHERE session_id = ? AND turn_seq >= ? ORDER BY turn_seq, id"));
    q.addBindValue(sessionId);
    q.addBindValue(fromTurnSeq);
    q.exec();
    QStringList restored;
    QHash<QString, bool> seen;
    while (q.next()) {
        const QString path = q.value(0).toString();
        if (seen.contains(path))
            continue;
        seen.insert(path, true);
        if (writeState(path, q.value(1).toBool(), q.value(2).toByteArray()))
            restored << path;
    }
    QSqlQuery del(db);
    del.prepare(
        QStringLiteral("DELETE FROM file_snapshots WHERE session_id = ? AND turn_seq >= ?"));
    del.addBindValue(sessionId);
    del.addBindValue(fromTurnSeq);
    del.exec();
    return restored;
}

bool CheckpointStore::restoreFile(const QString &sessionId, int turnSeq, const QString &absPath)
{
    for (const Snapshot &s : turn(sessionId, turnSeq))
        if (s.path == absPath)
            return writeState(absPath, s.existed, s.content);
    return false;
}

void CheckpointStore::forgetSession(const QString &sessionId)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("DELETE FROM file_snapshots WHERE session_id = ?"));
    q.addBindValue(sessionId);
    q.exec();
}

} // namespace skyrix
