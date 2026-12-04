#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QTemporaryDir>
#include <QtTest>

#include "FakeHttpServer.h"
#include "app/ProvidersController.h"
#include "core/Database.h"
#include "platform/SecretStore.h"
#include "providers/ProviderConnector.h"
#include "providers/ProviderRegistry.h"
#include "providers/anthropic/AnthropicProvider.h"

using namespace skyrix;

class TestProviders : public QObject {
    Q_OBJECT

    static QVariantMap row(ProvidersController &c, const QString &id)
    {
        for (const QVariant &v : c.providers())
            if (v.toMap().value("id") == id)
                return v.toMap();
        return {};
    }
    static QByteArray modelsPage(const QString &id, bool more, const QString &last)
    {
        QJsonObject m{{"id", id}, {"display_name", id}, {"max_input_tokens", 1000000}, {"max_tokens", 128000},
                      {"capabilities", QJsonObject{}}};
        return QJsonDocument(QJsonObject{{"data", QJsonArray{m}}, {"has_more", more}, {"last_id", last}}).toJson();
    }

private slots:
    void invalidKeyIsNotStored()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("p.db"), "prov-1");
        FakeHttpServer server;
        server.enqueue({401, {}, R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}})"});
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        ProvidersController c(&nam, &secrets, db.connectionName(), nullptr);
        c.connectProvider("anthropic", "sk-bad", server.baseUrl());
        QCOMPARE(row(c, "anthropic").value("status").toString(), QStringLiteral("checking"));
        QTRY_COMPARE(row(c, "anthropic").value("status").toString(), QStringLiteral("invalid"));
        QVERIFY(!secrets.read("provider/anthropic"));
        QVERIFY(!row(c, "anthropic").value("connected").toBool());
    }

    void validKeyStoredWithModelsFromApi()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("p.db"), "prov-2");
        FakeHttpServer server;
        server.enqueue({200, {}, modelsPage("claude-opus-5-5", true, "claude-opus-5-5")});
        server.enqueue({200, {}, modelsPage("claude-haiku-5-5", false, "claude-haiku-5-5")});
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        ProviderRegistry registry;
        registry.add(std::make_unique<anthropic::Provider>(&nam));
        ProvidersController c(&nam, &secrets, db.connectionName(), &registry);
        c.connectProvider("anthropic", "  sk-ant-good-1234  ", server.baseUrl());
        QTRY_COMPARE(row(c, "anthropic").value("status").toString(), QStringLiteral("connected"));
        QCOMPARE(*secrets.read("provider/anthropic"), QStringLiteral("sk-ant-good-1234"));
        QCOMPARE(row(c, "anthropic").value("keyHint").toString(), QStringLiteral("…1234"));
        QCOMPARE(row(c, "anthropic").value("modelCount").toInt(), 2);
        QCOMPARE(server.requests().size(), 2);
        QVERIFY(server.requests()[1].path.contains("after_id=claude-opus-5-5"));
        QCOMPARE(c.models().size(), 2);
        QCOMPARE(c.models().first().toMap().value("contextWindow").toLongLong(), 1000000);
        QCOMPARE(registry.allModels().size(), 2);

        // Restart: state and cached models come back without the network.
        ProvidersController again(&nam, &secrets, db.connectionName(), nullptr);
        QMetaObject::invokeMethod(&again, [&] {}, Qt::DirectConnection);
        again.load();
        QVERIFY(row(again, "anthropic").value("connected").toBool());
        QCOMPARE(again.models().size(), 2);

        // Remove deletes the key and the cache.
        c.removeProvider("anthropic");
        QVERIFY(!secrets.read("provider/anthropic"));
        QVERIFY(!row(c, "anthropic").value("connected").toBool());
        QCOMPARE(c.models().size(), 0);
    }

    void dismissErrorKeepsSavedKey()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("p.db"), "prov-3");
        FakeHttpServer server;
        server.enqueue({200, {}, modelsPage("m", false, "m")});
        server.enqueue({401, {}, "{}"});
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        ProvidersController c(&nam, &secrets, db.connectionName(), nullptr);
        c.connectProvider("anthropic", "sk-ant-first-key", server.baseUrl());
        QTRY_COMPARE(row(c, "anthropic").value("status").toString(), QStringLiteral("connected"));
        c.connectProvider("anthropic", "sk-ant-typo", server.baseUrl());
        QTRY_COMPARE(row(c, "anthropic").value("status").toString(), QStringLiteral("invalid"));
        c.dismissError("anthropic");
        QCOMPARE(*secrets.read("provider/anthropic"), QStringLiteral("sk-ant-first-key"));
        QCOMPARE(row(c, "anthropic").value("status").toString(), QStringLiteral("connected"));
    }

    void searchKeyCheckUsesPostAndHeader()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("p.db"), "prov-4");
        FakeHttpServer server;
        server.enqueue({200, {}, R"({"results":[]})"});
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        ProvidersController c(&nam, &secrets, db.connectionName(), nullptr);
        c.connectProvider("exa", "exa-key-123456", server.baseUrl());
        QTRY_COMPARE(row(c, "exa").value("status").toString(), QStringLiteral("connected"));
        const auto &req = server.requests().first();
        QCOMPARE(req.method, QByteArray("POST"));
        QCOMPARE(req.headers.value("x-api-key"), QByteArray("exa-key-123456"));
    }

    void unreachableIsAnErrorNotInvalid()
    {
        const ProviderSpec *spec = findProviderSpec("ollama");
        const ConnectResult r = ProviderConnector::classify(*spec, 0, 1, {}, "Connection refused");
        QCOMPARE(r.status, ConnectResult::Status::Unreachable);
        QVERIFY(r.message.contains("Ollama"));
        const ConnectResult brave = ProviderConnector::classify(
            *findProviderSpec("brave"), 422, 0, R"({"error":{"code":"SUBSCRIPTION_TOKEN_INVALID"}})", {});
        QCOMPARE(brave.status, ConnectResult::Status::InvalidKey);
    }
};

QTEST_MAIN(TestProviders)
#include "test_providers.moc"
