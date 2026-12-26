#include "core/Database.h"

#include <QList>
#include <QSqlDatabase>
#include <QSqlQuery>

namespace skyrix {

Database::Database(const QString &path, QString connectionName) : m_conn(std::move(connectionName))
{
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_conn);
        db.setDatabaseName(path);
        m_ok = db.open();
    }
    if (m_ok)
        m_ok = migrate();
}

Database::~Database()
{
    {
        QSqlDatabase db = QSqlDatabase::database(m_conn, false);
        if (db.isOpen())
            db.close();
    }
    QSqlDatabase::removeDatabase(m_conn);
}

bool Database::migrate()
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    const char *statements[] = {
        "PRAGMA journal_mode=WAL",
        // With the log a commit needs no wait for the disk (the file stays consistent): every
        // write runs on the UI thread, and a busy disk (a build) would hold it up.
        "PRAGMA synchronous=NORMAL",
        "CREATE TABLE IF NOT EXISTS usage ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, day TEXT NOT NULL,"
        " provider TEXT NOT NULL, model TEXT NOT NULL, project TEXT, session TEXT,"
        " input_tokens INTEGER NOT NULL DEFAULT 0, output_tokens INTEGER NOT NULL DEFAULT 0,"
        " cache_read_tokens INTEGER NOT NULL DEFAULT 0, cache_write_tokens INTEGER NOT NULL "
        "DEFAULT 0,"
        " cost_usd REAL)",
        "CREATE INDEX IF NOT EXISTS usage_at ON usage(at)",
        "CREATE INDEX IF NOT EXISTS usage_day ON usage(day)",
        // Provider connection state. Never contains secrets: the key lives in the
        // OS secret store; key_hint is only the last four characters.
        "CREATE TABLE IF NOT EXISTS provider_state ("
        " provider TEXT PRIMARY KEY, base_url TEXT, key_hint TEXT, connected_at INTEGER)",
        // Model list exactly as last returned by the provider API.
        "CREATE TABLE IF NOT EXISTS model_cache ("
        " provider TEXT PRIMARY KEY, json TEXT NOT NULL, fetched_at INTEGER NOT NULL)",
    };
    for (const char *s : statements)
        if (!q.exec(QString::fromLatin1(s)))
            return false;

    // Versioned migrations: each step runs once, in order, gated by user_version.
    // Never edit a released step; append a new one instead.
    static const QList<QList<const char *>> steps = {
        // 1: projects, sessions, provider-native message history (append-only).
        {
            "CREATE TABLE IF NOT EXISTS projects ("
            " id TEXT PRIMARY KEY, name TEXT NOT NULL, path TEXT NOT NULL UNIQUE,"
            " created_at INTEGER NOT NULL, expanded INTEGER NOT NULL DEFAULT 1)",
            "CREATE TABLE IF NOT EXISTS sessions ("
            " id TEXT PRIMARY KEY, project_id TEXT NOT NULL REFERENCES projects(id) ON DELETE "
            "CASCADE,"
            " title TEXT NOT NULL, model TEXT, provider TEXT, effort TEXT, permission TEXT,"
            " created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL)",
            "CREATE INDEX IF NOT EXISTS sessions_project ON sessions(project_id, updated_at)",
            "CREATE TABLE IF NOT EXISTS messages ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,"
            " seq INTEGER NOT NULL, role TEXT NOT NULL, provider TEXT, content_json TEXT NOT NULL,"
            " stop_reason TEXT, created_at INTEGER NOT NULL, UNIQUE(session_id, seq))",
            "CREATE TABLE IF NOT EXISTS app_settings (key TEXT PRIMARY KEY, value TEXT)",
        },
        // 2: file snapshots for undo / rewind (state before a turn first touched a file).
        {
            "CREATE TABLE IF NOT EXISTS file_snapshots ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT, session_id TEXT NOT NULL, turn_seq INTEGER NOT "
            "NULL,"
            " path TEXT NOT NULL, existed INTEGER NOT NULL, content BLOB, created_at INTEGER NOT "
            "NULL,"
            " UNIQUE(session_id, turn_seq, path))",
            "CREATE INDEX IF NOT EXISTS file_snapshots_session ON file_snapshots(session_id, "
            "turn_seq)",
        },
        // 3: subscription accounts of agent services (config folder per account, no secrets).
        {
            "CREATE TABLE IF NOT EXISTS agent_accounts ("
            " id TEXT PRIMARY KEY, service TEXT NOT NULL, label TEXT, config_dir TEXT NOT NULL,"
            " email TEXT, plan TEXT, signed_in INTEGER NOT NULL DEFAULT 0,"
            " active INTEGER NOT NULL DEFAULT 0, created_at INTEGER NOT NULL, checked_at INTEGER,"
            " five_hour REAL, weekly REAL, five_hour_resets INTEGER, weekly_resets INTEGER)",
        },
        // 4: models an account's plan offers, as its CLI reported them (JSON array).
        {
            "ALTER TABLE agent_accounts ADD COLUMN models TEXT",
        },
        // 5: side chats are sessions under another session (hidden from the sidebar).
        {
            "ALTER TABLE sessions ADD COLUMN parent_id TEXT NOT NULL DEFAULT ''",
        },
        // 6: what a session under another one is: "" = side chat, "agent" = a subagent.
        {
            "ALTER TABLE sessions ADD COLUMN kind TEXT NOT NULL DEFAULT ''",
        },
        // 7: sandbox sessions work in a git worktree (its folder, base commit and branch).
        {
            "ALTER TABLE sessions ADD COLUMN worktree TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE sessions ADD COLUMN sandbox_base TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE sessions ADD COLUMN sandbox_branch TEXT NOT NULL DEFAULT ''",
        },
        // 8: projects pinned to the top of the sidebar (when, ms; 0 = not pinned).
        {
            "ALTER TABLE projects ADD COLUMN pinned INTEGER NOT NULL DEFAULT 0",
        },
        // 9: the turn being written, block by block: a turn becomes a message only when it
        // ends, and one cut off by a crash would be lost.
        {
            "CREATE TABLE IF NOT EXISTS turn_journal ("
            " session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,"
            " pos INTEGER NOT NULL, role TEXT NOT NULL, provider TEXT, block_json TEXT NOT NULL,"
            " PRIMARY KEY(session_id, pos))",
        },
        // 10: usage by model call. call_id names the call (NULL = a whole turn), cli_session the
        // official CLI's conversation it is in. usage_files: the CLI histories read so far.
        // usage_v9: the figures as they were counted before.
        {
            "CREATE TABLE IF NOT EXISTS usage_v9 AS SELECT * FROM usage",
            "ALTER TABLE usage ADD COLUMN call_id TEXT",
            "ALTER TABLE usage ADD COLUMN cli_session TEXT NOT NULL DEFAULT ''",
            "CREATE UNIQUE INDEX IF NOT EXISTS usage_call ON usage(call_id)",
            "CREATE INDEX IF NOT EXISTS usage_cli_session ON usage(cli_session)",
            "CREATE TABLE IF NOT EXISTS usage_files (key TEXT PRIMARY KEY, stamp TEXT NOT NULL)",
            // The model's own id, as the CLI reports it since.
            "UPDATE usage SET model = substr(model, 12) WHERE model LIKE 'sub:claude:claude-%'",
            // "opus" meant the model that answered to it then: the one recorded nearest in time.
            "UPDATE usage SET model = COALESCE((SELECT m FROM (SELECT u.model AS m,"
            " MIN(abs(u.at - usage.at)) FROM usage u WHERE u.provider = usage.provider AND"
            " u.model LIKE 'claude-' || substr(usage.model, 12) || '-%')), model)"
            " WHERE model LIKE 'sub:claude:%'",
        },
    };
    if (!q.exec(QStringLiteral("PRAGMA user_version")) || !q.next())
        return false;
    const int version = q.value(0).toInt();
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    for (int v = version; v < steps.size(); ++v) {
        db.transaction();
        for (const char *s : steps[v]) {
            if (!q.exec(QString::fromLatin1(s))) {
                db.rollback();
                return false;
            }
        }
        if (!q.exec(QStringLiteral("PRAGMA user_version=%1").arg(v + 1))) {
            db.rollback();
            return false;
        }
        db.commit();
    }
    return q.exec(QStringLiteral("PRAGMA foreign_keys=ON"));
}

} // namespace skyrix
