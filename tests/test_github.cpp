#include "FakeHttpServer.h"
#include "app/GitHubAccount.h"
#include "platform/SecretStore.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTest>

using namespace skyrix;

namespace {
FakeHttpServer::Response json(const QJsonObject &o, int status = 200)
{
    return {status, {{"Content-Type", "application/json"}}, QJsonDocument(o).toJson()};
}
} // namespace

class TestGitHub : public QObject {
    Q_OBJECT
private slots:
    void deviceFlowSignsInAndStoresTheToken()
    {
        FakeHttpServer server;
        int polls = 0;
        server.route =
            [&](const FakeHttpServer::Request &r) -> std::optional<FakeHttpServer::Response> {
            if (r.path == "/login/device/code")
                return json({{"device_code", "dc-1"},
                             {"user_code", "ABCD-1234"},
                             {"verification_uri", "https://github.com/login/device"},
                             {"expires_in", 900},
                             {"interval", 0}});
            if (r.path == "/login/oauth/access_token")
                return ++polls < 2 ? json({{"error", "authorization_pending"}})
                                   : json({{"access_token", "gho_x"}, {"token_type", "bearer"}});
            if (r.path == "/user")
                return r.headers.value("authorization") == "Bearer gho_x"
                           ? json({{"login", "octo"}, {"name", "Octo Cat"}})
                           : json({{"message", "Bad credentials"}}, 401);
            return std::nullopt;
        };
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        GitHubAccount gh(&nam, &secrets, "client-1", server.baseUrl(), server.baseUrl());
        gh.setMinPollMs(10);
        QString opened, copied;
        gh.setOpenUrl([&](const QString &u) { opened = u; });
        gh.setCopyText([&](const QString &t) { copied = t; });

        gh.signIn();
        QTRY_COMPARE(gh.state(), QString("connecting"));
        QCOMPARE(gh.userCode(), QString("ABCD-1234"));
        gh.openVerification();
        QCOMPARE(copied, QString("ABCD-1234"));
        QCOMPARE(opened, QString("https://github.com/login/device"));
        QTRY_COMPARE(gh.state(), QString("signedIn"));
        QCOMPARE(gh.login(), QString("octo"));
        QCOMPARE(gh.name(), QString("Octo Cat"));
        QCOMPARE(gh.token(), QString("gho_x"));
        QVERIFY(gh.userCode().isEmpty());
        QVERIFY(polls >= 2);
        const QByteArray form = server.requests()[0].body;
        QVERIFY(form.contains("client_id=client-1"));
        QVERIFY(form.contains("scope=repo"));
        QVERIFY(secrets.read("github/account").value_or("").contains("gho_x"));

        // The next run is signed in from the store.
        GitHubAccount again(&nam, &secrets, "client-1", server.baseUrl(), server.baseUrl());
        QCOMPARE(again.state(), QString("signedIn"));
        QCOMPARE(again.login(), QString("octo"));

        gh.signOut();
        QCOMPARE(gh.state(), QString("signedOut"));
        QVERIFY(gh.token().isEmpty());
        QVERIFY(!secrets.read("github/account").has_value());
    }

    void declinedCodeAndBadTokenReportAnError()
    {
        FakeHttpServer server;
        server.route =
            [&](const FakeHttpServer::Request &r) -> std::optional<FakeHttpServer::Response> {
            if (r.path == "/login/device/code")
                return json({{"device_code", "dc"}, {"user_code", "X"}, {"interval", 0}});
            if (r.path == "/login/oauth/access_token")
                return json({{"error", "access_denied"}});
            return json({{"message", "Bad credentials"}}, 401);
        };
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        GitHubAccount gh(&nam, &secrets, "c", server.baseUrl(), server.baseUrl());
        gh.setMinPollMs(10);
        gh.signIn();
        QTRY_VERIFY(!gh.error().isEmpty());
        QCOMPARE(gh.state(), QString("signedOut"));

        gh.useToken("ghp_wrong");
        QTRY_VERIFY(!gh.busy());
        QCOMPARE(gh.state(), QString("signedOut"));
        QVERIFY(!gh.error().isEmpty());
        QVERIFY(!secrets.read("github/account").has_value());

        // Without an OAuth app only a token can connect.
        GitHubAccount noApp(&nam, &secrets, "", server.baseUrl(), server.baseUrl());
        QVERIFY(!noApp.deviceFlowAvailable());
        noApp.signIn();
        QCOMPARE(noApp.state(), QString("signedOut"));
    }
};

QTEST_MAIN(TestGitHub)
#include "test_github.moc"
