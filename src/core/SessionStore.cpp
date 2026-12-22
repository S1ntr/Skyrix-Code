#include "core/SessionStore.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>

#include <algorithm>

namespace skyrix {

namespace {

QDateTime fromMs(const QVariant &v) { return QDateTime::fromMSecsSinceEpoch(v.toLongLong()); }

SessionRecord readSession(const QSqlQuery &q)
{
    SessionRecord s;
    s.id = q.value(0).toString();
    s.projectId = q.value(1).toString();
    s.title = q.value(2).toString();
    s.model = q.value(3).toString();
    s.provider = q.value(4).toString();
    s.effort = q.value(5).toString();
    s.permission = q.value(6).toString();
    s.createdAt = fromMs(q.value(7));
    s.updatedAt = fromMs(q.value(8));
    s.parentId = q.value(9).toString();
    s.kind = q.value(10).toString();
    s.worktree = q.value(11).toString();
    s.sandboxBase = q.value(12).toString();
    s.sandboxBranch = q.value(13).toString();
    return s;
}

const char *kSessionColumns =
    "id, project_id, title, model, provider, effort, permission, created_at, updated_at, parent_id,"
    " kind, worktree, sandbox_base, sandbox_branch";

} // namespace

SessionStore::SessionStore(QString connectionName) : m_conn(std::move(connectionName)) {}

QList<ProjectRecord> SessionStore::projects() const
{
    QList<ProjectRecord> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.exec(QStringLiteral("SELECT id, name, path, created_at, expanded, pinned FROM projects"
                          " ORDER BY created_at, rowid"));
    while (q.next())
        out.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
                    fromMs(q.value(3)), q.value(4).toBool(), q.value(5).toLongLong()});
    return out;
}

std::optional<ProjectRecord> SessionStore::projectByPath(const QString &path) const
{
    for (const ProjectRecord &p : projects())
        if (p.path == path)
            return p;
    return std::nullopt;
}

bool SessionStore::addProject(const ProjectRecord &p)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("INSERT INTO projects(id, name, path, created_at, expanded, pinned)"
                             " VALUES(?, ?, ?, ?, ?, ?)"));
    q.addBindValue(p.id);
    q.addBindValue(p.name);
    q.addBindValue(p.path);
    q.addBindValue(p.createdAt.toMSecsSinceEpoch());
    q.addBindValue(p.expanded ? 1 : 0);
    q.addBindValue(p.pinnedAt);
    return q.exec();
}

bool SessionStore::removeProject(const QString &id)
{
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "DELETE FROM messages WHERE session_id IN (SELECT id FROM sessions WHERE project_id = ?)"));
    q.addBindValue(id);
    bool ok = q.exec();
    q.prepare(QStringLiteral("DELETE FROM sessions WHERE project_id = ?"));
    q.addBindValue(id);
    ok = ok && q.exec();
    q.prepare(QStringLiteral("DELETE FROM projects WHERE id = ?"));
    q.addBindValue(id);
    ok = ok && q.exec();
    if (ok)
        return db.commit();
    db.rollback();
    return false;
}

bool SessionStore::setExpanded(const QString &id, bool expanded)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("UPDATE projects SET expanded = ? WHERE id = ?"));
    q.addBindValue(expanded ? 1 : 0);
    q.addBindValue(id);
    return q.exec();
}

bool SessionStore::setPinned(const QString &id, qint64 at)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("UPDATE projects SET pinned = ? WHERE id = ?"));
    q.addBindValue(at);
    q.addBindValue(id);
    return q.exec() && q.numRowsAffected() > 0;
}

QList<SessionRecord> SessionStore::sessions(const QString &projectId) const
{
    QList<SessionRecord> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT %1 FROM sessions WHERE project_id = ? AND parent_id = ''"
                             " ORDER BY updated_at DESC")
                  .arg(QLatin1String(kSessionColumns)));
    q.addBindValue(projectId);
    q.exec();
    while (q.next())
        out.append(readSession(q));
    return out;
}

std::optional<SessionRecord> SessionStore::session(const QString &id) const
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(
        QStringLiteral("SELECT %1 FROM sessions WHERE id = ?").arg(QLatin1String(kSessionColumns)));
    q.addBindValue(id);
    if (q.exec() && q.next())
        return readSession(q);
    return std::nullopt;
}

std::optional<SessionRecord> SessionStore::childSession(const QString &parentId) const
{
    if (parentId.isEmpty())
        return std::nullopt;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT %1 FROM sessions WHERE parent_id = ? AND kind = ''"
                             " ORDER BY created_at DESC LIMIT 1")
                  .arg(QLatin1String(kSessionColumns)));
    q.addBindValue(parentId);
    if (q.exec() && q.next())
        return readSession(q);
    return std::nullopt;
}

QList<SessionRecord> SessionStore::agentSessions(const QString &parentId) const
{
    QList<SessionRecord> out;
    if (parentId.isEmpty())
        return out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT %1 FROM sessions WHERE parent_id = ? AND kind = 'agent'"
                             " ORDER BY created_at, rowid")
                  .arg(QLatin1String(kSessionColumns)));
    q.addBindValue(parentId);
    q.exec();
    while (q.next())
        out.append(readSession(q));
    return out;
}

bool SessionStore::addSession(const SessionRecord &s)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(
        QStringLiteral("INSERT INTO sessions(%1) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")
            .arg(QLatin1String(kSessionColumns)));
    q.addBindValue(s.id);
    q.addBindValue(s.projectId);
    q.addBindValue(s.title);
    q.addBindValue(s.model);
    q.addBindValue(s.provider);
    q.addBindValue(s.effort);
    q.addBindValue(s.permission);
    q.addBindValue(s.createdAt.toMSecsSinceEpoch());
    q.addBindValue(s.updatedAt.toMSecsSinceEpoch());
    q.addBindValue(s.parentId.isNull() ? QStringLiteral("") : s.parentId); // NOT NULL column
    q.addBindValue(s.kind.isNull() ? QStringLiteral("") : s.kind);
    q.addBindValue(s.worktree.isNull() ? QStringLiteral("") : s.worktree);
    q.addBindValue(s.sandboxBase.isNull() ? QStringLiteral("") : s.sandboxBase);
    q.addBindValue(s.sandboxBranch.isNull() ? QStringLiteral("") : s.sandboxBranch);
    return q.exec();
}

bool SessionStore::updateSession(const SessionRecord &s)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("UPDATE sessions SET title = ?, model = ?, provider = ?, effort = ?,"
                             " permission = ?, updated_at = ?, worktree = ?, sandbox_base = ?,"
                             " sandbox_branch = ? WHERE id = ?"));
    q.addBindValue(s.title);
    q.addBindValue(s.model);
    q.addBindValue(s.provider);
    q.addBindValue(s.effort);
    q.addBindValue(s.permission);
    q.addBindValue(s.updatedAt.toMSecsSinceEpoch());
    q.addBindValue(s.worktree.isNull() ? QStringLiteral("") : s.worktree);
    q.addBindValue(s.sandboxBase.isNull() ? QStringLiteral("") : s.sandboxBase);
    q.addBindValue(s.sandboxBranch.isNull() ? QStringLiteral("") : s.sandboxBranch);
    q.addBindValue(s.id);
    return q.exec();
}

QStringList SessionStore::sessionsContaining(const QString &text) const
{
    QStringList out;
    if (text.isEmpty())
        return out;
    QString pattern = text;
    pattern.replace(QLatin1Char('!'), QLatin1String("!!"))
        .replace(QLatin1Char('%'), QLatin1String("!%"))
        .replace(QLatin1Char('_'), QLatin1String("!_"));
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT DISTINCT session_id FROM messages"
                             " WHERE content_json LIKE ? ESCAPE '!' AND session_id IN"
                             " (SELECT id FROM sessions WHERE parent_id = '')"));
    q.addBindValue(QLatin1Char('%') + pattern + QLatin1Char('%'));
    if (q.exec())
        while (q.next())
            out.append(q.value(0).toString());
    return out;
}

bool SessionStore::removeSession(const QString &id)
{
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM messages WHERE session_id = ? OR session_id IN"
                             " (SELECT id FROM sessions WHERE parent_id = ?)"));
    q.addBindValue(id);
    q.addBindValue(id);
    bool ok = q.exec();
    q.prepare(QStringLiteral("DELETE FROM sessions WHERE parent_id = ?"));
    q.addBindValue(id);
    ok = ok && q.exec();
    q.prepare(QStringLiteral("DELETE FROM sessions WHERE id = ?"));
    q.addBindValue(id);
    ok = ok && q.exec();
    if (ok)
        return db.commit();
    db.rollback();
    return false;
}

QList<MessageRecord> SessionStore::messages(const QString &sessionId) const
{
    QList<MessageRecord> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT id, seq, role, provider, content_json, stop_reason, created_at"
                             " FROM messages WHERE session_id = ? ORDER BY seq"));
    q.addBindValue(sessionId);
    q.exec();
    while (q.next()) {
        MessageRecord m;
        m.id = q.value(0).toLongLong();
        m.sessionId = sessionId;
        m.seq = q.value(1).toInt();
        m.role = q.value(2).toString();
        m.provider = q.value(3).toString();
        m.content = QJsonDocument::fromJson(q.value(4).toByteArray()).array();
        m.stopReason = q.value(5).toString();
        m.createdAt = fromMs(q.value(6));
        out.append(m);
    }
    return out;
}

QList<MessageRecord> SessionStore::messagesSinceAnswer(const QString &sessionId,
                                                       bool skipPartial) const
{
    QList<MessageRecord> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    // The content of an answer is never read.
    q.prepare(QStringLiteral("SELECT id, seq, role, provider, stop_reason, created_at,"
                             " CASE role WHEN 'assistant' THEN '' ELSE content_json END"
                             " FROM messages WHERE session_id = ? ORDER BY seq DESC"));
    q.setForwardOnly(true);
    q.addBindValue(sessionId);
    q.exec();
    for (bool last = true; q.next(); last = false) {
        MessageRecord m;
        m.id = q.value(0).toLongLong();
        m.sessionId = sessionId;
        m.seq = q.value(1).toInt();
        m.role = q.value(2).toString();
        m.provider = q.value(3).toString();
        m.stopReason = q.value(4).toString();
        m.createdAt = fromMs(q.value(5));
        if (m.role == QLatin1String("assistant")) {
            if (last && skipPartial &&
                (m.stopReason == QLatin1String("interrupted") ||
                 m.stopReason == QLatin1String("failed") ||
                 m.stopReason == QLatin1String("closed")))
                continue;
            break;
        }
        m.content = QJsonDocument::fromJson(q.value(6).toByteArray()).array();
        out.prepend(m);
    }
    return out;
}

bool SessionStore::appendMessage(MessageRecord &m)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT COALESCE(MAX(seq), 0) FROM messages WHERE session_id = ?"));
    q.addBindValue(m.sessionId);
    if (!q.exec() || !q.next())
        return false;
    m.seq = q.value(0).toInt() + 1;
    if (!m.createdAt.isValid())
        m.createdAt = QDateTime::currentDateTime();
    q.prepare(QStringLiteral("INSERT INTO messages(session_id, seq, role, provider, content_json,"
                             " stop_reason, created_at) VALUES(?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(m.sessionId);
    q.addBindValue(m.seq);
    q.addBindValue(m.role);
    q.addBindValue(m.provider);
    q.addBindValue(QString::fromUtf8(QJsonDocument(m.content).toJson(QJsonDocument::Compact)));
    q.addBindValue(m.stopReason);
    q.addBindValue(m.createdAt.toMSecsSinceEpoch());
    if (!q.exec())
        return false;
    m.id = q.lastInsertId().toLongLong();
    return true;
}

bool SessionStore::keepBlock(const QString &sessionId, int pos, const QString &role,
                             const QString &provider, const QJsonObject &block)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO turn_journal(session_id, pos, role, provider,"
                             " block_json) VALUES(?, ?, ?, ?, ?)"));
    q.addBindValue(sessionId);
    q.addBindValue(pos);
    q.addBindValue(role);
    q.addBindValue(provider);
    q.addBindValue(QString::fromUtf8(QJsonDocument(block).toJson(QJsonDocument::Compact)));
    return q.exec();
}

bool SessionStore::clearTurn(const QString &sessionId)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("DELETE FROM turn_journal WHERE session_id = ?"));
    q.addBindValue(sessionId);
    return q.exec();
}

bool SessionStore::finishTurn(MessageRecord &m)
{
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    if (appendMessage(m) && clearTurn(m.sessionId))
        return db.commit();
    db.rollback();
    return false;
}

int SessionStore::recoverTurns()
{
    QList<MessageRecord> turns;
    {
        QSqlQuery q(QSqlDatabase::database(m_conn));
        q.setForwardOnly(true);
        q.exec(QStringLiteral("SELECT session_id, role, provider, block_json FROM turn_journal"
                              " ORDER BY session_id, pos"));
        while (q.next()) {
            const QString id = q.value(0).toString();
            const QString role = q.value(1).toString();
            if (turns.isEmpty() || turns.last().sessionId != id || turns.last().role != role) {
                MessageRecord m;
                m.sessionId = id;
                m.role = role;
                m.provider = q.value(2).toString();
                if (role == QLatin1String("assistant"))
                    m.stopReason = QStringLiteral("closed");
                turns.append(m);
            }
            turns.last().content.append(QJsonDocument::fromJson(q.value(3).toByteArray()).object());
        }
    }
    int recovered = 0;
    for (MessageRecord &m : turns) {
        // Only thinking is no answer worth keeping.
        const bool worth = std::any_of(m.content.begin(), m.content.end(), [](const auto &b) {
            return b.toObject().value("type").toString() != QLatin1String("thinking");
        });
        if (worth ? finishTurn(m) : clearTurn(m.sessionId))
            recovered += worth;
    }
    return recovered;
}

qint64 SessionStore::lastContextTokens(const QString &sessionId) const
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral(
        "SELECT input_tokens + cache_read_tokens + cache_write_tokens + output_tokens"
        " FROM usage WHERE session = ? ORDER BY at DESC, id DESC LIMIT 1"));
    q.addBindValue(sessionId);
    if (q.exec() && q.next())
        return q.value(0).toLongLong();
    return -1;
}

bool SessionStore::truncateFrom(const QString &sessionId, int fromSeq)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("DELETE FROM messages WHERE session_id = ? AND seq >= ?"));
    q.addBindValue(sessionId);
    q.addBindValue(fromSeq);
    return q.exec();
}

QString SessionStore::setting(const QString &key, const QString &fallback) const
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT value FROM app_settings WHERE key = ?"));
    q.addBindValue(key);
    if (q.exec() && q.next())
        return q.value(0).toString();
    return fallback;
}

bool SessionStore::setSetting(const QString &key, const QString &value)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("INSERT INTO app_settings(key, value) VALUES(?, ?)"
                             " ON CONFLICT(key) DO UPDATE SET value = excluded.value"));
    q.addBindValue(key);
    q.addBindValue(value);
    return q.exec();
}

} // namespace skyrix
