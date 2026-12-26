#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

#include "app/UsageSync.h"
#include "core/Database.h"
#include "core/UsageImport.h"
#include "core/UsageStore.h"

using namespace skyrix;

namespace {

QByteArray line(const QJsonObject &o)
{
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

void put(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

const QDateTime kStart = QDateTime::fromString("2026-12-01T10:00:00.000Z", Qt::ISODateWithMs);
QString at(int seconds) { return kStart.addSecs(seconds).toUTC().toString(Qt::ISODateWithMs); }

QByteArray claudeCall(const QString &id, int seconds, int in, int out,
                      const QString &model = "claude-opus-5-5", const QString &tool = {})
{
    QJsonArray content;
    if (!tool.isEmpty())
        content.append(QJsonObject{{"type", "tool_use"}, {"id", tool}, {"name", "Bash"}});
    return line(
        {{"type", "assistant"},
         {"timestamp", at(seconds)},
         {"cwd", "C:/dev/app/src"},
         {"message", QJsonObject{{"id", id},
                                 {"model", model},
                                 {"content", content},
                                 {"usage", QJsonObject{{"input_tokens", in},
                                                       {"output_tokens", out},
                                                       {"cache_read_input_tokens", 10},
                                                       {"cache_creation_input_tokens", 5}}}}}});
}

// The CLI writes the type first.
QByteArray costState(const QString &model, int in, int out, int read, int write)
{
    return "{\"type\":\"cost-state\",\"modelUsage\":{\"" + model.toUtf8() + "\":" +
           QJsonDocument(QJsonObject{{"inputTokens", in},
                                     {"outputTokens", out},
                                     {"cacheReadInputTokens", read},
                                     {"cacheCreationInputTokens", write}})
               .toJson(QJsonDocument::Compact) +
           "}}\n";
}

QByteArray varint(quint64 v)
{
    QByteArray out;
    do {
        out.append(char((v & 0x7f) | (v > 0x7f ? 0x80 : 0)));
        v >>= 7;
    } while (v);
    return out;
}
QByteArray num(int field, quint64 v) { return varint(quint64(field) << 3) + varint(v); }
QByteArray bytes(int field, const QByteArray &v)
{
    return varint((quint64(field) << 3) | 2) + varint(quint64(v.size())) + v;
}

} // namespace

class TestUsageImport : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<Database> m_db;

    QString path(const QString &rel) const { return m_dir->filePath(rel); }
    usageimport::Result import() { return usageimport::run(path("skyrix.db"), m_dir->path()); }
    void exec(const QString &sql)
    {
        QSqlQuery q(QSqlDatabase::database("import-test"));
        QVERIFY2(q.exec(sql), qPrintable(q.lastError().text()));
    }
    QVariant value(const QString &sql)
    {
        QSqlQuery q(QSqlDatabase::database("import-test"));
        return q.exec(sql) && q.next() ? q.value(0) : QVariant();
    }
    qint64 tokens(const QString &where = "1")
    {
        return value("SELECT COALESCE(SUM(input_tokens+output_tokens+cache_read_tokens+"
                     "cache_write_tokens),0) FROM usage WHERE " +
                     where)
            .toLongLong();
    }
    void turn(int seconds, int in, int out, int read, int write, const QString &provider,
              const QString &session = "s1")
    {
        UsageRecord r;
        r.at = kStart.addSecs(seconds);
        r.provider = provider;
        r.model = "claude-opus-5-5";
        r.session = session;
        r.usage = {in, out, read, write};
        QVERIFY(UsageStore("import-test").record(r));
    }

private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_db = std::make_unique<Database>(path("skyrix.db"), "import-test");
        QVERIFY(m_db->isOpen());
    }
    void cleanup()
    {
        m_db.reset();
        m_dir.reset();
    }

    void callsCountOnce()
    {
        UsageStore store("import-test");
        UsageRecord r;
        r.at = kStart;
        r.provider = "claude-subscription";
        r.model = "claude-opus-5-5";
        r.callId = "msg_1";
        r.usage = {100, 1, 50, 0};
        QVERIFY(store.recordCall(r));
        r.usage = {100, 80, 50, 0};
        r.session = "s1";
        QVERIFY(store.recordCall(r));
        r.usage = {100, 3, 50, 0}; // an older figure changes nothing
        r.session = "other";
        QVERIFY(store.recordCall(r));
        QCOMPARE(value("SELECT COUNT(*) FROM usage").toInt(), 1);
        QCOMPARE(tokens(), 230);
        QCOMPARE(value("SELECT session FROM usage").toString(), "s1");
        r.callId.clear();
        QVERIFY(!store.recordCall(r));
    }

    void claudeWithSubagentsAndCopies()
    {
        const QByteArray main = claudeCall("m1", 1, 100, 10) + claudeCall("m1", 1, 100, 40) +
                                claudeCall("m2", 5, 7, 3) +
                                claudeCall("x", 6, 0, 0, "<synthetic>") + "not json\n";
        // The same conversation in two accounts' folders, further along in the second.
        put(path("accounts/claude/a/projects/p/cli1.jsonl"), main);
        put(path("accounts/claude/b/projects/p/cli1.jsonl"), main + claudeCall("m3", 9, 1, 1));
        put(path("accounts/claude/a/projects/p/cli1/subagents/agent-1.jsonl"),
            claudeCall("s1", 3, 1000, 500));
        const auto r = import();
        QVERIFY(r.ok);
        QVERIFY(r.changed);
        QCOMPARE(value("SELECT COUNT(*) FROM usage").toInt(), 4);
        QCOMPARE(tokens(), 155 + 25 + 17 + 1515);
        QCOMPARE(value("SELECT COUNT(DISTINCT cli_session) FROM usage").toInt(), 1);
        // Nothing new: nothing read, nothing counted again.
        const auto again = import();
        QCOMPARE(again.filesRead, 0);
        QVERIFY(!again.changed);
        QCOMPARE(tokens(), 155 + 25 + 17 + 1515);
    }

    void claudeCallsOnlyTheTotalsKnow()
    {
        put(path("accounts/claude/a/projects/p/c.jsonl"),
            claudeCall("m1", 1, 100, 10) + costState("claude-opus-5-5[1m]", 100, 10, 10, 5) +
                claudeCall("m2", 20, 50, 5) + costState("claude-opus-5-5", 400, 25, 20, 10));
        QVERIFY(import().ok);
        // 400 in, 25 out in all; the calls listed have 150 and 15.
        QCOMPARE(tokens(), 400 + 25 + 20 + 10);
        QCOMPARE(
            value("SELECT input_tokens FROM usage WHERE call_id LIKE 'claude:extra:%'").toInt(),
            250);
    }

    void sessionsAndProjects()
    {
        exec("INSERT INTO app_settings (key, value) VALUES "
             "('cli.session.claude:acc:skyrix-1', 'cli1 abc partial')");
        put(path("accounts/claude/a/projects/p/cli1.jsonl"), claudeCall("m1", 1, 1, 1));
        QVERIFY(import().ok);
        QCOMPARE(value("SELECT session FROM usage").toString(), "skyrix-1");
    }

    void turnsGiveWayToCalls()
    {
        // As older versions recorded it: only the last answer of the turn.
        turn(10, 7, 3, 10, 5, "claude-subscription");
        // A turn whose transcript is gone keeps its figures.
        turn(5000, 9, 9, 0, 0, "claude-subscription", "gone");
        exec("INSERT INTO app_settings (key, value) VALUES ('cli.session.claude:a:s1', 'cli1 h')");
        put(path("accounts/claude/a/projects/p/cli1.jsonl"),
            claudeCall("m1", 1, 100, 40) + claudeCall("m2", 9, 7, 3));
        QVERIFY(import().ok);
        QCOMPARE(tokens("session='s1'"), 155 + 25);
        QCOMPARE(tokens("session='gone'"), 18);
        QVERIFY(!import().changed);
    }

    void recentTurnWaitsForItsCalls()
    {
        UsageRecord r;
        r.at = QDateTime::currentDateTime();
        r.provider = "codex-subscription";
        r.model = "sub:codex:x";
        r.session = "s1";
        r.usage = {5, 5, 0, 0};
        QVERIFY(UsageStore("import-test").record(r));
        QVERIFY(import().ok);
        QCOMPARE(value("SELECT COUNT(*) FROM usage WHERE call_id IS NULL").toInt(), 1);
    }

    void codexTotals()
    {
        const auto count = [](int s, int in, int cached, int out) {
            const QJsonObject u{
                {"input_tokens", in}, {"cached_input_tokens", cached}, {"output_tokens", out}};
            return line({{"timestamp", at(s)},
                         {"type", "event_msg"},
                         {"payload", QJsonObject{{"type", "token_count"},
                                                 {"info", QJsonObject{{"total_token_usage", u},
                                                                      {"last_token_usage", u}}}}}});
        };
        put(path("accounts/codex/a/sessions/2026/rollout-1.jsonl"),
            line({{"type", "session_meta"},
                  {"payload", QJsonObject{{"id", "t1"}, {"cwd", "C:/dev/app"}}}}) +
                line({{"type", "turn_context"}, {"payload", QJsonObject{{"model", "gpt-6-sol"}}}}) +
                count(1, 100, 40, 10) + count(2, 100, 40, 10) + count(3, 300, 140, 30));
        QVERIFY(import().ok);
        QCOMPARE(value("SELECT COUNT(*) FROM usage").toInt(), 2); // told twice, counted once
        QCOMPARE(tokens(), 330);
        QCOMPARE(value("SELECT SUM(cache_read_tokens) FROM usage").toInt(), 140);
        QCOMPARE(value("SELECT DISTINCT model FROM usage").toString(), "sub:codex:gpt-6-sol");
    }

    void openCodeMessages()
    {
        const QString file = path("accounts/opencode/a/data/opencode/opencode.db");
        QDir().mkpath(QFileInfo(file).path());
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "oc");
            db.setDatabaseName(file);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("CREATE TABLE session_v2 (id, parent_id, directory, time_created, "
                           "tokens_input, tokens_output, tokens_reasoning, tokens_cache_read, "
                           "tokens_cache_write)"));
            QVERIFY(q.exec("CREATE TABLE session_message (id, session_id, type, time_created, "
                           "data)"));
            QVERIFY(q.exec("INSERT INTO session_v2 VALUES ('ses', NULL, 'C:/dev/app', 1000, 130, "
                           "20, 5, 7, 0)"));
            QVERIFY(
                q.exec("INSERT INTO session_message VALUES ('m1','ses','assistant',2000,"
                       "'{\"model\":{\"id\":\"big-pickle\",\"providerID\":\"opencode\"},\"tokens\":"
                       "{\"input\":100,\"output\":20,\"reasoning\":5,\"cache\":{\"read\":7,"
                       "\"write\":0}}}')"));
            db.close();
        }
        QSqlDatabase::removeDatabase("oc");
        QVERIFY(import().ok);
        QCOMPARE(tokens("call_id='opencode:m1'"), 132);
        QCOMPARE(tokens(), 162); // the title's 30 are in the session's totals only
        QCOMPARE(value("SELECT DISTINCT model FROM usage").toString(),
                 "sub:opencode:opencode/big-pickle");
    }

    void antigravityHistory()
    {
        const QString file =
            path("accounts/antigravity/a/.gemini/antigravity-cli/conversations/conv.db");
        QDir().mkpath(QFileInfo(file).path());
        const QByteArray usage =
            num(2, 1000) + num(3, 50) + num(5, 200) + num(9, 30) + num(10, 20) + bytes(11, "resp1");
        const QByteArray data = bytes(1, bytes(4, usage) + bytes(21, "Gemini Helium (Medium)"));
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "ag");
            db.setDatabaseName(file);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("CREATE TABLE gen_metadata (idx INTEGER, data BLOB)"));
            QVERIFY(q.exec("CREATE TABLE steps (metadata BLOB)"));
            q.prepare("INSERT INTO gen_metadata VALUES (0, ?)");
            q.addBindValue(data);
            QVERIFY(q.exec());
            q.prepare("INSERT INTO steps VALUES (?)");
            q.addBindValue(bytes(1, num(1, 1796120000)) + bytes(9, bytes(11, "resp1")));
            QVERIFY(q.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase("ag");
        QVERIFY(import().ok);
        QCOMPARE(tokens(), 1250);
        QCOMPARE(value("SELECT model FROM usage").toString(), "sub:antigravity:gemini-helium");
        QCOMPARE(value("SELECT at FROM usage").toLongLong(), 1796120000000);
    }

    // In the app: on a thread of its own, telling the statistics only when something changed.
    void syncRunsBesideTheApp()
    {
        put(path("accounts/claude/a/projects/p/cli1.jsonl"), claudeCall("m1", 1, 100, 10));
        UsageSync sync(path("skyrix.db"), m_dir->path());
        QSignalSpy imported(&sync, &UsageSync::imported);
        QSignalSpy finished(&sync, &UsageSync::finished);
        sync.start();
        QVERIFY(sync.running());
        QVERIFY(finished.wait(10000));
        QVERIFY(finished.first().first().toBool());
        QCOMPARE(imported.count(), 1);
        QCOMPARE(tokens(), 125);
        sync.start();
        QVERIFY(finished.wait(10000));
        QCOMPARE(imported.count(), 1);
        sync.start(); // closing the app while it reads
    }

    // Dev: the import of real histories into a *copy* of a database.
    void realCopy()
    {
        const QString db = qEnvironmentVariable("SKYRIX_IMPORT_DB");
        if (db.isEmpty())
            QSKIP("SKYRIX_IMPORT_DB not set");
        {
            Database migrate(db, "real-copy");
            QVERIFY(migrate.isOpen());
        }
        QElapsedTimer t;
        t.start();
        const auto r = usageimport::run(db, qEnvironmentVariable("SKYRIX_IMPORT_DIR"));
        qInfo() << r.ok << r.filesRead << "files" << t.elapsed() << "ms";
        t.start();
        const auto again = usageimport::run(db, qEnvironmentVariable("SKYRIX_IMPORT_DIR"));
        qInfo() << "again" << again.filesRead << "files" << again.changed << t.elapsed() << "ms";
        QVERIFY(r.ok);
    }
};

QTEST_GUILESS_MAIN(TestUsageImport)
#include "test_usageimport.moc"
