#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QtTest>

#include "FakeHttpServer.h"
#include "providers/ProviderRegistry.h"
#include "providers/anthropic/AnthropicProvider.h"

using namespace skyrix;
using Type = AgentEvent::Type;

class TestAnthropicTransport : public QObject {
    Q_OBJECT

    static QByteArray fixture()
    {
        QFile f(QFINDTESTDATA("fixtures/anthropic_tool_turn.sse"));
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    }
    static ChatRequest request()
    {
        ChatRequest r;
        r.model = "claude-opus-5-5";
        r.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "hi"}}};
        return r;
    }

    struct Run {
        QList<AgentEvent> events;
        bool ok = false;
        QJsonArray content;
        QString stopReason;
        bool done = false;
    };
    static Run run(ProviderStream *s, int timeoutMs = 5000)
    {
        Run r;
        QObject::connect(s, &ProviderStream::event, [&r](const AgentEvent &e) { r.events.append(e); });
        QObject::connect(s, &ProviderStream::finished,
                         [&r](bool ok, const QJsonArray &c, const QString &sr) {
                             r.ok = ok;
                             r.content = c;
                             r.stopReason = sr;
                             r.done = true;
                         });
        QTest::qWaitFor([&r] { return r.done; }, timeoutMs);
        return r;
    }

private slots:
    void streamsAndSendsHeaders()
    {
        FakeHttpServer server;
        server.enqueue({200, {{"Content-Type", "text/event-stream"}}, fixture()});
        QNetworkAccessManager nam;
        anthropic::Provider p(&nam, QUrl(server.baseUrl()));
        p.setApiKey("sk-test");
        const Run r = run(p.stream(request(), this));
        QVERIFY2(r.done, "stream did not finish");

        QVERIFY(r.ok);
        QCOMPARE(r.stopReason, QStringLiteral("tool_use"));
        QCOMPARE(r.content.size(), 4);
        QCOMPARE(server.requests().size(), 1);
        const auto &req = server.requests().first();
        QCOMPARE(req.path, QByteArray("/v1/messages"));
        QCOMPARE(req.headers.value("x-api-key"), QByteArray("sk-test"));
        QCOMPARE(req.headers.value("anthropic-version"), QByteArray("2026-10-21"));
        QCOMPARE(QJsonDocument::fromJson(req.body).object().value("model").toString(),
                 QStringLiteral("claude-opus-5-5"));
    }

    void retriesOverloadBeforeFirstToken()
    {
        FakeHttpServer server;
        server.enqueue({529, {{"retry-after", "0"}}, R"({"type":"error","error":{"type":"overloaded_error","message":"Overloaded"}})"});
        server.enqueue({200, {{"Content-Type", "text/event-stream"}}, fixture()});
        QNetworkAccessManager nam;
        anthropic::Provider p(&nam, QUrl(server.baseUrl()));
        p.setApiKey("k");
        const Run r = run(p.stream(request(), this));
        QVERIFY2(r.done, "stream did not finish");
        QVERIFY(r.ok);
        QCOMPARE(server.requests().size(), 2);
        for (const auto &e : r.events)
            QVERIFY(e.type != Type::Error);
    }

    void authErrorIsFinal()
    {
        FakeHttpServer server;
        server.enqueue({401, {}, R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}})"});
        QNetworkAccessManager nam;
        anthropic::Provider p(&nam, QUrl(server.baseUrl()));
        p.setApiKey("bad");
        const Run r = run(p.stream(request(), this));
        QVERIFY2(r.done, "stream did not finish");
        QVERIFY(!r.ok);
        QVERIFY(r.content.isEmpty());
        QCOMPARE(server.requests().size(), 1);
        QCOMPARE(r.events.last().type, Type::Error);
        QCOMPARE(r.events.last().errorType, QStringLiteral("authentication_error"));
        QCOMPARE(r.events.last().text, QStringLiteral("invalid x-api-key"));
    }

    void inactivityTimeoutFailsAfterContent()
    {
        const QByteArray partial =
            "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"id\":\"m\",\"usage\":{}}}\n\n"
            "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n";
        FakeHttpServer server;
        FakeHttpServer::Response stall{200, {}, partial};
        stall.stall = true;
        server.enqueue(stall);
        QNetworkAccessManager nam;
        anthropic::Provider p(&nam, QUrl(server.baseUrl()));
        p.setApiKey("k");
        p.setTransportOptions({3, 300, 10});
        const Run r = run(p.stream(request(), this));
        QVERIFY2(r.done, "stream did not finish");
        QVERIFY(!r.ok);
        QCOMPARE(server.requests().size(), 1); // content was produced: no retry
        QCOMPARE(r.events.last().errorType, QStringLiteral("timeout"));
    }

    void cancelEmitsFinishedOnce()
    {
        FakeHttpServer server;
        FakeHttpServer::Response stall{200, {}, ": keep-alive\n\n"};
        stall.stall = true;
        server.enqueue(stall);
        QNetworkAccessManager nam;
        anthropic::Provider p(&nam, QUrl(server.baseUrl()));
        p.setApiKey("k");
        ProviderStream *s = p.stream(request(), this);
        QSignalSpy spy(s, &ProviderStream::finished);
        QTRY_COMPARE(server.requests().size(), 1);
        s->cancel();
        s->cancel();
        QCOMPARE(spy.count(), 1);
        QVERIFY(!spy.first().at(0).toBool());
    }

    void testConnection()
    {
        FakeHttpServer server;
        server.enqueue({200, {}, R"({"data":[]})"});
        QNetworkAccessManager nam;
        anthropic::Provider p(&nam, QUrl(server.baseUrl()));
        p.setApiKey("k");
        bool done = false, ok = false;
        p.testConnection([&](bool o, QString) { ok = o; done = true; });
        QTRY_VERIFY(done);
        QVERIFY(ok);
        QCOMPARE(server.requests().first().path, QByteArray("/v1/models"));
    }

    void registryResolvesModels()
    {
        QNetworkAccessManager nam;
        ProviderRegistry reg;
        reg.add(std::make_unique<anthropic::Provider>(&nam));
        QVERIFY(reg.provider("anthropic"));
        QCOMPARE(reg.allModels().size(), 0); // nothing until fetched from the API
        ModelInfo m;
        m.id = "claude-opus-5-5";
        static_cast<anthropic::Provider *>(reg.provider("anthropic"))->setModels({m});
        QCOMPARE(reg.providerForModel("claude-opus-5-5"), reg.provider("anthropic"));
        QVERIFY(!reg.providerForModel("gpt-5"));
    }
};

QTEST_MAIN(TestAnthropicTransport)
#include "test_anthropic_transport.moc"
