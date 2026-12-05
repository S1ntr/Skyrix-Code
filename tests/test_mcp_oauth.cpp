#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUrlQuery>
#include <QtTest>

#include "FakeHttpServer.h"
#include "mcp/McpOAuth.h"
#include "platform/SecretStore.h"

using namespace skyrix;

namespace {
FakeHttpServer::Response json(const QJsonObject &o, int status = 200)
{
    return {status, {{"Content-Type", "application/json"}}, QJsonDocument(o).toJson()};
}
QString formValue(const QByteArray &body, const QString &key)
{
    return QUrlQuery(QString::fromUtf8(body)).queryItemValue(key, QUrl::FullyDecoded);
}
} // namespace

class TestMcpOAuth : public QObject {
    Q_OBJECT
private slots:
    void parts()
    {
        QCOMPARE(McpOAuth::canonicalResource(QUrl("HTTPS://Mcp.Example.com:443/mcp/")),
                 QString("https://mcp.example.com/mcp"));
        QCOMPARE(McpOAuth::canonicalResource(QUrl("http://127.0.0.1:8080/")),
                 QString("http://127.0.0.1:8080"));
        const QByteArray h =
            R"(Bearer error="invalid_token", resource_metadata="https://x.com/.well-known/oauth-protected-resource", scope="files:read files:write")";
        QCOMPARE(McpOAuth::challengeParam(h, "resource_metadata"),
                 QString("https://x.com/.well-known/oauth-protected-resource"));
        QCOMPARE(McpOAuth::challengeParam(h, "scope"), QString("files:read files:write"));
        QCOMPARE(McpOAuth::challengeParam("Bearer realm=api,error=insufficient_scope", "error"),
                 QString("insufficient_scope"));
        QVERIFY(McpOAuth::challengeParam(h, "missing").isEmpty());
        QCOMPARE(McpOAuth::resourceMetadataUrls(QUrl("https://x.com/v1/mcp")),
                 QList<QUrl>({QUrl("https://x.com/.well-known/oauth-protected-resource/v1/mcp"),
                              QUrl("https://x.com/.well-known/oauth-protected-resource")}));
        QCOMPARE(
            McpOAuth::authServerMetadataUrls(QUrl("https://auth.x.com/tenant")),
            QList<QUrl>({QUrl("https://auth.x.com/.well-known/oauth-authorization-server/tenant"),
                         QUrl("https://auth.x.com/.well-known/openid-configuration/tenant"),
                         QUrl("https://auth.x.com/tenant/.well-known/openid-configuration")}));
        QCOMPARE(McpOAuth::authServerMetadataUrls(QUrl("https://auth.x.com")).size(), 2);
        QCOMPARE(McpOAuth::pkceChallenge("dBjftJeZ4CVP-mJ0kz3_HL7bh5tS-y_zL_zLjBp3Vs8"),
                 QString("4eTuRVdxNtU-pICsGab3FgUIxGt86zcROXprumAbAlI"));
    }

    // Discovery, registration, the browser coming back to the loopback port, the token, then
    // a refresh; tokens land in the secret store in pieces.
    void signsInWithDiscoveryAndRegistration()
    {
        FakeHttpServer server;
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        McpOAuth oauth(&nam, &secrets);
        const QString base = server.baseUrl();
        const QString mcpUrl = base + "/mcp";
        QUrl opened;
        oauth.setOpenUrl([&](const QUrl &u) {
            opened = u;
            return true;
        });
        server.enqueue(json({{"resource", mcpUrl},
                             {"authorization_servers", QJsonArray{base}},
                             {"scopes_supported", QJsonArray{"read", "write"}}}));
        server.enqueue(json({{"issuer", base},
                             {"authorization_endpoint", base + "/authorize"},
                             {"token_endpoint", base + "/token"},
                             {"registration_endpoint", base + "/register"},
                             {"scopes_supported", QJsonArray{"read", "write", "offline_access"}},
                             {"code_challenge_methods_supported", QJsonArray{"S256"}}}));
        server.enqueue(json({{"client_id", "client-1"}}, 201));
        const QString longToken(3000, 'a'); // more than one secret-store piece
        server.enqueue(json({{"access_token", longToken},
                             {"refresh_token", "r1"},
                             {"token_type", "Bearer"},
                             {"expires_in", 3600}}));

        bool done = false, ok = false;
        QString error;
        const QByteArray challenge = "Bearer resource_metadata=\"" + base.toUtf8() +
                                     "/.well-known/oauth-protected-resource/mcp\"";
        oauth.signIn(mcpUrl, challenge, {}, [&](bool o, const QString &e) {
            ok = o;
            error = e;
            done = true;
        });
        QVERIFY(oauth.signingIn(mcpUrl));
        QVERIFY(QTest::qWaitFor([&] { return opened.isValid(); }, 10000));
        QCOMPARE(oauth.pendingUrl(mcpUrl), opened);
        const QUrlQuery q(opened);
        QCOMPARE(opened.path(), QString("/authorize"));
        QCOMPARE(q.queryItemValue("client_id"), QString("client-1"));
        QCOMPARE(q.queryItemValue("response_type"), QString("code"));
        QCOMPARE(q.queryItemValue("code_challenge_method"), QString("S256"));
        QCOMPARE(q.queryItemValue("resource", QUrl::FullyDecoded), mcpUrl);
        QCOMPARE(q.queryItemValue("scope", QUrl::FullyDecoded),
                 QString("read write offline_access"));
        const QUrl redirect(q.queryItemValue("redirect_uri", QUrl::FullyDecoded));
        QCOMPARE(redirect.host(), QString("localhost"));
        QCOMPARE(redirect.path(), QString("/callback"));

        // The registration asked for a public client with this redirect.
        const QJsonObject reg = QJsonDocument::fromJson(server.requests()[2].body).object();
        QCOMPARE(reg.value("redirect_uris").toArray().first().toString(), redirect.toString());
        QCOMPARE(reg.value("token_endpoint_auth_method").toString(), QString("none"));

        // A forged answer (wrong state) is turned away; the real one goes through.
        QUrl back(QStringLiteral("http://127.0.0.1:%1/callback").arg(redirect.port()));
        back.setQuery("code=bad&state=forged");
        QNetworkReply *forged = nam.get(QNetworkRequest(back));
        QVERIFY(QTest::qWaitFor([&] { return forged->isFinished(); }, 10000));
        QCOMPARE(forged->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 400);
        forged->deleteLater();
        QVERIFY(!done);
        back.setQuery("code=the-code&state=" + q.queryItemValue("state"));
        QNetworkReply *page = nam.get(QNetworkRequest(back));
        QVERIFY(QTest::qWaitFor([&] { return done; }, 10000));
        QVERIFY2(ok, qPrintable(error));
        page->deleteLater();
        QVERIFY(!oauth.signingIn(mcpUrl));

        const QByteArray tokenBody = server.requests()[3].body;
        QCOMPARE(formValue(tokenBody, "grant_type"), QString("authorization_code"));
        QCOMPARE(formValue(tokenBody, "code"), QString("the-code"));
        QCOMPARE(formValue(tokenBody, "resource"), mcpUrl);
        QCOMPARE(McpOAuth::pkceChallenge(formValue(tokenBody, "code_verifier").toLatin1()),
                 q.queryItemValue("code_challenge"));

        QCOMPARE(oauth.accessToken(mcpUrl), longToken);
        QVERIFY(oauth.canRefresh(mcpUrl));
        // Stored in pieces and read back by a new instance (next app start).
        QVERIFY(secrets.read("mcp-oauth:" + mcpUrl + "#3").has_value());
        McpOAuth again(&nam, &secrets);
        QCOMPARE(again.accessToken(mcpUrl + "/"), longToken);
        QCOMPARE(again.tokens(mcpUrl)->clientId, QString("client-1"));

        // Refresh: a rotated refresh token is kept; two callers share one request.
        server.enqueue(json({{"access_token", "a2"}, {"refresh_token", "r2"}, {"expires_in", 30}}));
        int answers = 0;
        again.refresh(mcpUrl, [&](bool o, const QString &) { answers += o ? 1 : 100; });
        again.refresh(mcpUrl, [&](bool o, const QString &) { answers += o ? 1 : 100; });
        QVERIFY(QTest::qWaitFor([&] { return answers == 2; }, 10000));
        QCOMPARE(server.requests().size(), 5);
        QCOMPARE(formValue(server.requests()[4].body, "refresh_token"), QString("r1"));
        QCOMPARE(again.accessToken(mcpUrl), QString("a2"));
        QCOMPARE(again.tokens(mcpUrl)->refreshToken, QString("r2"));
        QVERIFY(again.tokens(mcpUrl)->expired()); // 30 s left: refreshed before use

        // A refresh token the server rejects is dropped: the next step is a sign-in.
        server.enqueue(json({{"error", "invalid_grant"}}, 400));
        bool refused = false;
        again.refresh(
            mcpUrl, [&](bool o, const QString &e) { refused = !o && e.contains("invalid_grant"); });
        QVERIFY(QTest::qWaitFor([&] { return refused; }, 10000));
        QVERIFY(!again.canRefresh(mcpUrl));

        again.forget(mcpUrl);
        QVERIFY(!again.signedIn(mcpUrl));
        QVERIFY(!secrets.read("mcp-oauth:" + mcpUrl).has_value());
    }

    // A configured client ID skips registration; a server without metadata falls back to
    // the default endpoints; cancelling ends the wait.
    void configuredClientAndCancel()
    {
        FakeHttpServer server;
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        McpOAuth oauth(&nam, &secrets);
        QUrl opened;
        oauth.setOpenUrl([&](const QUrl &u) {
            opened = u;
            return true;
        });
        for (int i = 0; i < 4; ++i) // no resource metadata (2), no server metadata (2)
            server.enqueue({404, {}, "no"});
        McpOAuthOptions opts;
        opts.clientId = "mine";
        opts.scopes = "a b";
        bool done = false, ok = true;
        QString error;
        oauth.signIn(server.baseUrl() + "/mcp", {}, opts, [&](bool o, const QString &e) {
            ok = o;
            error = e;
            done = true;
        });
        QVERIFY(QTest::qWaitFor([&] { return opened.isValid(); }, 10000));
        QCOMPARE(opened.path(), QString("/authorize"));
        QCOMPARE(QUrlQuery(opened).queryItemValue("client_id"), QString("mine"));
        QCOMPARE(QUrlQuery(opened).queryItemValue("scope", QUrl::FullyDecoded), QString("a b"));
        QCOMPARE(server.requests().size(), 4);
        oauth.cancel(server.baseUrl() + "/mcp");
        QVERIFY(done);
        QVERIFY(!ok && !error.isEmpty());
    }

    // No registration endpoint and no client ID: a clear error, no browser.
    void needsClientIdWithoutRegistration()
    {
        FakeHttpServer server;
        QNetworkAccessManager nam;
        McpOAuth oauth(&nam, nullptr);
        bool openedBrowser = false;
        oauth.setOpenUrl([&](const QUrl &) { return openedBrowser = true; });
        const QString base = server.baseUrl();
        server.enqueue(json({{"authorization_servers", QJsonArray{base}}}));
        server.enqueue(
            json({{"authorization_endpoint", base + "/a"}, {"token_endpoint", base + "/t"}}));
        QString error;
        bool done = false;
        oauth.signIn(base, {}, {}, [&](bool, const QString &e) {
            error = e;
            done = true;
        });
        QVERIFY(QTest::qWaitFor([&] { return done; }, 10000));
        QVERIFY(error.contains("clientId"));
        QVERIFY(!openedBrowser);
    }

    // Against real servers, only on request (SKYRIX_NET_TESTS=1): discovery and registration
    // up to the browser step, which is not opened.
    void realServers()
    {
        if (qEnvironmentVariableIsEmpty("SKYRIX_NET_TESTS"))
            QSKIP("network test; set SKYRIX_NET_TESTS=1");
        QNetworkAccessManager nam;
        for (const QString url : {"https://mcp.linear.app/mcp", "https://mcp.notion.com/mcp"}) {
            McpOAuth oauth(&nam, nullptr);
            QUrl opened;
            oauth.setOpenUrl([&](const QUrl &u) {
                opened = u;
                return true;
            });
            QString error;
            oauth.signIn(url, {}, {}, [&](bool, const QString &e) { error = e; });
            QVERIFY2(QTest::qWaitFor([&] { return opened.isValid() || !error.isEmpty(); }, 30000),
                     qPrintable(url));
            QVERIFY2(error.isEmpty(), qPrintable(url + ": " + error));
            qInfo().noquote() << url << "->" << opened.toString().left(160);
            QVERIFY(!QUrlQuery(opened).queryItemValue("client_id").isEmpty());
            oauth.cancel(url);
        }
    }
};

QTEST_GUILESS_MAIN(TestMcpOAuth)
#include "test_mcp_oauth.moc"
