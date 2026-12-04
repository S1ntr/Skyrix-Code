#include "core/Database.h"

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
        "CREATE TABLE IF NOT EXISTS usage ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, day TEXT NOT NULL,"
        " provider TEXT NOT NULL, model TEXT NOT NULL, project TEXT, session TEXT,"
        " input_tokens INTEGER NOT NULL DEFAULT 0, output_tokens INTEGER NOT NULL DEFAULT 0,"
        " cache_read_tokens INTEGER NOT NULL DEFAULT 0, cache_write_tokens INTEGER NOT NULL DEFAULT 0,"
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
    return true;
}

} // namespace skyrix
