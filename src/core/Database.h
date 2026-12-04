#pragma once

#include <QString>

namespace skyrix {

// Opens (and migrates) the app's SQLite database. One connection per process,
// identified by name; stores use it via QSqlDatabase::database(name).
class Database {
public:
    Database(const QString &path, QString connectionName = QStringLiteral("skyrix"));
    ~Database();
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    bool isOpen() const { return m_ok; }
    QString connectionName() const { return m_conn; }

private:
    bool migrate();
    QString m_conn;
    bool m_ok = false;
};

} // namespace skyrix
