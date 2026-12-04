#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "FakeHttpServer.h"
#include "app/SessionManager.h"
#include "app/StatsController.h"
#include "app/TranscriptModel.h"
#include "core/Database.h"
#include "core/SessionStore.h"
#include "core/UsageStore.h"
#include "providers/ProviderRegistry.h"
#include "providers/anthropic/AnthropicProvider.h"

using namespace skyrix;

class TestSessions : public QObject {
    Q_OBJECT

    static QByteArray fixture(const char *name)
    {
        QFile f(QFINDTESTDATA(QStringLiteral("fixtures/") + QLatin1String(name)));
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    }
    static FakeHttpServer::Response sse(const char *name)
    {
        return {200, {{"Content-Type", "text/event-stream"}}, fixture(name)};
    }

    struct Env {
        QTemporaryDir dir;
        Database db{dir.filePath("t.db"), QStringLiteral("sessions-test")};
        FakeHttpServer server;
        QNetworkAccessManager nam;
        ProviderRegistry registry;
        StatsController stats{db.connectionName()};
        QString projectDir = dir.filePath("proj");
        Env()
        {
            auto p = std::make_unique<anthropic::Provider>(&nam, QUrl(server.baseUrl()));
            p->setApiKey("sk-test");
            ModelInfo m;
            m.id = "claude-opus-5-5";
            m.provider = "anthropic";
            m.thinking = ThinkingMode::AdaptiveOnly;
            p->setModels({m});
            registry.add(std::move(p));
            QDir().mkpath(projectDir + "/.git");
            QFile head(projectDir + "/.git/HEAD");
            head.open(QIODevice::WriteOnly);
            head.write("ref: refs/heads/feature/x\n");
        }
    };

    static bool waitIdle(SessionManager &sm)
    {
        return QTest::qWaitFor([&sm] { return !sm.running(); }, 5000);
    }

private slots:
    void transcriptBatchesText()
    {
        TranscriptModel t;
        QSignalSpy changed(&t, &QAbstractItemModel::dataChanged);
        TranscriptModel::Item a{QStringLiteral("assistant")};
        a.streaming = true;
        const int row = t.append(a);
        t.appendText(row, "a");
        t.appendText(row, "b");
        QCOMPARE(changed.count(), 0); // batched
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(t.data(t.index(row), TranscriptModel::TextRole).toString(), QStringLiteral("ab"));
        t.appendText(row, "c");
        t.reset({});
        QTest::qWait(80); // pending flush must not touch removed rows
        QCOMPARE(t.rowCount(), 0);
    }

    void helpers()
    {
        const QDateTime now(QDate(2026, 12, 4), QTime(12, 0));
        QCOMPARE(SessionManager::relativeTime(now.addSecs(-10), now), QStringLiteral("now"));
        QCOMPARE(SessionManager::relativeTime(now.addSecs(-300), now), QStringLiteral("5m"));
        QCOMPARE(SessionManager::relativeTime(now.addSecs(-7200), now), QStringLiteral("2h"));
        QCOMPARE(SessionManager::relativeTime(now.addDays(-2), now), QStringLiteral("Wed"));
        QCOMPARE(SessionManager::relativeTime(now.addDays(-20), now), QStringLiteral("14 Nov"));
        QCOMPARE(SessionManager::titleFrom("\n  Fix the build  \nmore"),
                 QStringLiteral("Fix the build"));
        QVERIFY(SessionManager::titleFrom(QString(100, 'a')).endsWith(QChar(0x2026)));

        // Consecutive user turns (after a failed turn) are merged only when sending.
        QList<MessageRecord> msgs(3);
        msgs[0].role = "user";
        msgs[0].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "a"}}};
        msgs[1].role = "user";
        msgs[1].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "b"}}};
        msgs[2].role = "assistant";
        msgs[2].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "c"}}};
        const QJsonArray h = SessionManager::buildHistory(msgs);
        QCOMPARE(h.size(), 2);
        QCOMPARE(h[0].toObject()["content"].toArray().size(), 2);
    }

    void storeMigratesAndPersists()
    {
        QTemporaryDir dir;
        {
            Database db(dir.filePath("s.db"), "store-test");
            QVERIFY(db.isOpen());
            SessionStore store(db.connectionName());
            QVERIFY(store.addProject({"p1", "P", "/tmp/p", QDateTime::currentDateTime(), true}));
            QVERIFY(!store.addProject(
                {"p2", "P", "/tmp/p", QDateTime::currentDateTime(), true})); // unique path
            const QDateTime t = QDateTime::currentDateTime();
            QVERIFY(store.addSession({"s1", "p1", "T", "m", "anthropic", "high", "ask", t, t}));
            MessageRecord m;
            m.sessionId = "s1";
            m.role = "user";
            m.content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "x"}}};
            QVERIFY(store.appendMessage(m));
            QCOMPARE(m.seq, 1);
            QVERIFY(store.appendMessage(m));
            QCOMPARE(m.seq, 2);
        }
        {
            Database db(dir.filePath("s.db"), "store-test2"); // reopen: migrations are idempotent
            QVERIFY(db.isOpen());
            SessionStore store(db.connectionName());
            QCOMPARE(store.messages("s1").size(), 2);
            QVERIFY(store.removeProject("p1"));
            QVERIFY(!store.session("s1"));
            QCOMPARE(store.messages("s1").size(), 0);
        }
    }

    void sendStreamsPersistsAndResendsHistory()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        QCOMPARE(sm.model(), QStringLiteral("claude-opus-5-5"));

        const QString pid = sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        QVERIFY(!pid.isEmpty());
        QCOMPARE(sm.currentProjectId(), pid);
        const QVariantMap proj = sm.projects().first().toMap();
        QCOMPARE(proj["branch"].toString(), QStringLiteral("feature/x"));

        QVERIFY(sm.send("Say hi\nplease"));
        QVERIFY(sm.running());
        const QString sid = sm.currentSessionId();
        QVERIFY(!sid.isEmpty());
        QVERIFY(waitIdle(sm));

        auto *t = sm.transcript();
        QCOMPARE(t->rowCount(), 3); // user, thinking, assistant
        auto kind = [t](int r) {
            return t->data(t->index(r, 0), TranscriptModel::KindRole).toString();
        };
        auto text = [t](int r) {
            return t->data(t->index(r, 0), TranscriptModel::TextRole).toString();
        };
        QCOMPARE(kind(1), QStringLiteral("thinking"));
        QCOMPARE(text(1), QStringLiteral("Simple greeting."));
        QCOMPARE(kind(2), QStringLiteral("assistant"));
        QCOMPARE(text(2), QStringLiteral("Hello there."));
        QVERIFY(!t->data(t->index(2, 0), TranscriptModel::StreamingRole).toBool());

        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sid);
        QCOMPARE(msgs.size(), 2);
        QCOMPARE(msgs[1].role, QStringLiteral("assistant"));
        QCOMPARE(msgs[1].content[0].toObject()["signature"].toString(), QStringLiteral("SIG123"));
        QCOMPARE(store.session(sid)->title, QStringLiteral("Say hi"));

        UsageStore usage(env.db.connectionName());
        const UsageTotals tot = usage.totals(QDateTime::fromMSecsSinceEpoch(0));
        QCOMPARE(tot.requests, 1);
        QCOMPARE(tot.usage.inputTokens, 50);

        QVERIFY(sm.send("again"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.server.requests().size(), 2);
        const QJsonObject body = QJsonDocument::fromJson(env.server.requests()[1].body).object();
        const QJsonArray sent = body["messages"].toArray();
        QCOMPARE(sent.size(), 3);
        QCOMPARE(sent[1].toObject()["content"].toArray()[0].toObject()["signature"].toString(),
                 QStringLiteral("SIG123"));
        QVERIFY(body["system"].toString().contains(QStringLiteral("Skyrix")) ||
                QJsonDocument(body["system"].toArray()).toJson().contains("Skyrix"));
        QCOMPARE(store.messages(sid).size(), 4);

        // A fresh manager rebuilds the transcript from stored turns.
        SessionManager sm2(env.db.connectionName(), &env.registry, &env.stats);
        sm2.openSession(sid);
        QCOMPARE(sm2.transcript()->rowCount(), 6);
    }

    void recordsCostWhenProviderReportsPrices()
    {
        Env env;
        ModelInfo m;
        m.id = "claude-opus-5-5";
        m.provider = "anthropic";
        m.pricingKnown = true;
        m.pricing = {2.0, 10.0, 0, 0}; // USD per million tokens
        env.registry.provider("anthropic")->setModels({m});
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("hi"));
        QVERIFY(waitIdle(sm));
        const UsageTotals tot =
            UsageStore(env.db.connectionName()).totals(QDateTime::fromMSecsSinceEpoch(0));
        QVERIFY(tot.costComplete);
        QVERIFY(qAbs(tot.costUsd - (50 * 2.0 + 12 * 10.0) / 1e6) < 1e-12);
    }

    void toolTurnIsNotPersisted()
    {
        Env env;
        env.server.enqueue(sse("anthropic_tool_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("read it"));
        QVERIFY(waitIdle(sm));
        SessionStore store(env.db.connectionName());
        QCOMPARE(store.messages(sm.currentSessionId()).size(), 1);
        auto *t = sm.transcript();
        QCOMPARE(t->data(t->index(t->rowCount() - 1, 0), TranscriptModel::KindRole).toString(),
                 QStringLiteral("error"));
    }

    void errorThenRetry()
    {
        Env env;
        env.server.enqueue(
            {400,
             {},
             R"({"type":"error","error":{"type":"invalid_request_error","message":"bad"}})"});
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("hi"));
        QVERIFY(waitIdle(sm));
        auto *t = sm.transcript();
        QCOMPARE(t->data(t->index(1, 0), TranscriptModel::KindRole).toString(),
                 QStringLiteral("error"));
        QVERIFY(sm.canRetry());
        sm.retry();
        QVERIFY(sm.running());
        QVERIFY(!sm.canRetry());
        QVERIFY(waitIdle(sm));
        QVERIFY(!sm.canRetry()); // history now ends with the assistant turn
        SessionStore store(env.db.connectionName());
        QCOMPARE(store.messages(sm.currentSessionId()).size(), 2);
    }

    void stopCancels()
    {
        Env env;
        FakeHttpServer::Response r = sse("anthropic_text_turn.sse");
        r.body = r.body.left(r.body.indexOf("event: content_block_start")); // message_start only
        r.stall = true;
        env.server.enqueue(r);
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("long task"));
        QTest::qWait(200);
        QVERIFY(sm.running());
        sm.stop();
        QVERIFY(!sm.running());
        auto *t = sm.transcript();
        QCOMPARE(t->data(t->index(t->rowCount() - 1, 0), TranscriptModel::KindRole).toString(),
                 QStringLiteral("notice"));
        // The stopped turn is not stored; the next send merges both user turns.
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QVERIFY(sm.send("next"));
        QVERIFY(waitIdle(sm));
        const QJsonObject body =
            QJsonDocument::fromJson(env.server.requests().last().body).object();
        QCOMPARE(body["messages"].toArray().size(), 1);
    }

    void queueDrainsInOrder()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("first"));
        QVERIFY(sm.running());
        QVERIFY(sm.send("second")); // queued, not sent yet
        QCOMPARE(sm.queue().size(), 1);
        QCOMPARE(sm.queue()[0].toMap()["text"].toString(), QStringLiteral("second"));
        QTRY_COMPARE_WITH_TIMEOUT(env.server.requests().size(), 2, 5000);
        QVERIFY(sm.queue().isEmpty());
        QVERIFY(waitIdle(sm));
        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sm.currentSessionId());
        QCOMPARE(msgs.size(), 4);
        QCOMPARE(msgs[2].content[0].toObject()["text"].toString(), QStringLiteral("second"));
    }

    void sendNowInterruptsAndQueuePauses()
    {
        Env env;
        FakeHttpServer::Response stalled = sse("anthropic_text_turn.sse");
        stalled.body = stalled.body.left(stalled.body.indexOf("event: content_block_start"));
        stalled.stall = true;
        env.server.enqueue(stalled);
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("long"));
        QVERIFY(sm.send("later"));
        QVERIFY(sm.send("edit me"));
        QCOMPARE(sm.queue().size(), 2);
        QTest::qWait(150);

        // Edit: taken out of the queue, back to the composer.
        const QString editId = sm.queue()[1].toMap()["id"].toString();
        QCOMPARE(sm.takeQueued(editId), QStringLiteral("edit me"));
        QCOMPARE(sm.queue().size(), 1);

        // Ctrl+Enter: interrupts the running turn and sends immediately.
        QVERIFY(sm.sendNow("urgent"));
        QTRY_COMPARE_WITH_TIMEOUT(env.server.requests().size(), 2, 5000);
        const QJsonArray sent =
            QJsonDocument::fromJson(env.server.requests()[1].body).object()["messages"].toArray();
        QCOMPARE(sent.size(), 1); // "long" + "urgent" merged into one user turn
        QCOMPARE(sent[0].toObject()["content"].toArray().size(), 2);

        // The completed "urgent" turn drains the queue ("later").
        QTRY_COMPARE_WITH_TIMEOUT(env.server.requests().size(), 3, 5000);
        QVERIFY(waitIdle(sm));
        QVERIFY(sm.queue().isEmpty());
    }

    void stopPausesQueue()
    {
        Env env;
        FakeHttpServer::Response stalled = sse("anthropic_text_turn.sse");
        stalled.body = stalled.body.left(stalled.body.indexOf("event: content_block_start"));
        stalled.stall = true;
        env.server.enqueue(stalled);
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("long"));
        QVERIFY(sm.send("queued"));
        QTest::qWait(150);
        sm.stop();
        QTest::qWait(100);
        QCOMPARE(sm.queue().size(), 1); // paused, not sent
        QCOMPARE(env.server.requests().size(), 1);
        sm.sendQueuedNow(sm.queue()[0].toMap()["id"].toString());
        QVERIFY(sm.queue().isEmpty());
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.server.requests().size(), 2);
        sm.removeQueued("missing"); // no-op
    }

    void noProviderShowsError()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("n.db"), "noprov-test");
        ProviderRegistry empty;
        SessionManager sm(db.connectionName(), &empty, nullptr);
        sm.addProject(dir.path());
        QVERIFY(sm.send("hi"));
        QVERIFY(!sm.running());
        auto *t = sm.transcript();
        QCOMPARE(t->rowCount(), 2);
        QCOMPARE(t->data(t->index(1, 0), TranscriptModel::KindRole).toString(),
                 QStringLiteral("error"));
    }
};

QTEST_MAIN(TestSessions)
#include "test_sessions.moc"
