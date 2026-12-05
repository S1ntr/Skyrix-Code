#include <QDir>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

#include "core/AppHome.h"

using namespace skyrix;

namespace {
void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

void makeDb(const QString &path, const QString &dir)
{
    QDir().mkpath(dir);
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "mk");
        db.setDatabaseName(path);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec("CREATE TABLE agent_accounts (id TEXT, config_dir TEXT)"));
        QVERIFY(q.exec("CREATE TABLE messages (id INTEGER, content_json TEXT)"));
        QVERIFY(q.exec("CREATE TABLE app_settings (key TEXT, value TEXT)"));
        q.prepare("INSERT INTO agent_accounts VALUES ('a', ?)");
        q.addBindValue(dir + "/accounts/claude/a");
        QVERIFY(q.exec());
        q.prepare("INSERT INTO messages VALUES (1, ?)");
        q.addBindValue(QString(R"([{"type":"image","path":"%1/attachments/x.png"}])").arg(dir));
        QVERIFY(q.exec());
        q.prepare("INSERT INTO app_settings VALUES ('queues', ?)");
        q.addBindValue(QString(R"({"s":[{"path":"%1/attachments/y.png"}]})").arg(dir));
        QVERIFY(q.exec());
        db.close();
    }
    QSqlDatabase::removeDatabase("mk");
}

QString value(const QString &dbPath, const QString &sql)
{
    QString out;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "rd");
        db.setDatabaseName(dbPath);
        if (db.open()) {
            QSqlQuery q(db);
            if (q.exec(sql) && q.next())
                out = q.value(0).toString();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase("rd");
    return out;
}
} // namespace

class TestAppHome : public QObject {
    Q_OBJECT
private slots:
    void homeIsDotSkyrixCode() { QCOMPARE(appHomeDir(), QDir::homePath() + "/.skyrix-code"); }

    // Data moves once, paths in the database follow it, Qt's cache stays, the user's own
    // folders in the new home are kept.
    void movesDataAndRewritesPaths()
    {
        QTemporaryDir tmp;
        const QString oldDir = tmp.filePath("old"), newDir = tmp.filePath("new");
        makeDb(oldDir + "/skyrix.db", oldDir);
        write(oldDir + "/layout.ini", "[ui]\nx=1\n");
        write(oldDir + "/accounts/claude/a/.claude.json", "{}");
        write(oldDir + "/attachments/x.png", "png");
        write(oldDir + "/cache/qmlcache/c", "c");
        write(oldDir + "/skills/old/SKILL.md", "old");
        write(newDir + "/skills/mine/SKILL.md", "mine");

        QString why;
        QCOMPARE(migrateAppHome(oldDir, newDir, &why), newDir);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(read(newDir + "/layout.ini"), QByteArray("[ui]\nx=1\n"));
        QCOMPARE(read(newDir + "/accounts/claude/a/.claude.json"), QByteArray("{}"));
        QCOMPARE(read(newDir + "/attachments/x.png"), QByteArray("png"));
        QVERIFY(!QFile::exists(newDir + "/cache"));
        QVERIFY(QFile::exists(newDir + "/skills/mine/SKILL.md"));
        QVERIFY(!QFile::exists(newDir + "/skills/old"));
        QVERIFY(QFile::exists(oldDir + "/skills/old/SKILL.md")); // not moved, so not removed
        QVERIFY(!QFile::exists(oldDir + "/skyrix.db"));
        QVERIFY(!QFile::exists(oldDir + "/accounts"));
        QVERIFY(QFile::exists(oldDir + "/cache/qmlcache/c"));

        const QString db = newDir + "/skyrix.db";
        QCOMPARE(value(db, "SELECT config_dir FROM agent_accounts"),
                 QDir::cleanPath(newDir) + "/accounts/claude/a");
        QVERIFY(
            value(db, "SELECT content_json FROM messages").contains(newDir + "/attachments/x.png"));
        QVERIFY(!value(db, "SELECT content_json FROM messages").contains(oldDir));
        QVERIFY(
            value(db, "SELECT value FROM app_settings").contains(newDir + "/attachments/y.png"));

        // Second start: nothing to do.
        QCOMPARE(migrateAppHome(oldDir, newDir, &why), newDir);
    }

    void freshInstallUsesNewHome()
    {
        QTemporaryDir tmp;
        QCOMPARE(migrateAppHome(tmp.filePath("none"), tmp.filePath("new")), tmp.filePath("new"));
    }

    // An existing database in the new home is never overwritten.
    void keepsExistingNewDatabase()
    {
        QTemporaryDir tmp;
        const QString oldDir = tmp.filePath("old"), newDir = tmp.filePath("new");
        write(oldDir + "/skyrix.db", "old");
        write(newDir + "/skyrix.db", "new");
        QCOMPARE(migrateAppHome(oldDir, newDir), newDir);
        QCOMPARE(read(newDir + "/skyrix.db"), QByteArray("new"));
        QCOMPARE(read(oldDir + "/skyrix.db"), QByteArray("old"));
    }

#ifdef Q_OS_WIN
    // Another Skyrix has the database open: stay in the old folder, change nothing.
    void databaseInUseStaysPut()
    {
        QTemporaryDir tmp;
        const QString oldDir = tmp.filePath("old"), newDir = tmp.filePath("new");
        makeDb(oldDir + "/skyrix.db", oldDir);
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "busy");
        db.setDatabaseName(oldDir + "/skyrix.db");
        QVERIFY(db.open());
        QSqlQuery(db).exec("BEGIN IMMEDIATE");
        QString why;
        QCOMPARE(migrateAppHome(oldDir, newDir, &why), oldDir);
        QVERIFY(!why.isEmpty());
        QVERIFY(!QFile::exists(newDir + "/skyrix.db"));
        QSqlQuery(db).exec("ROLLBACK");
        db.close();
        db = {};
        QSqlDatabase::removeDatabase("busy");
    }
#endif
};

QTEST_GUILESS_MAIN(TestAppHome)
#include "test_apphome.moc"
