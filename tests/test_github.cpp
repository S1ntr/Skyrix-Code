#include "FakeHttpServer.h"
#include "app/GitHubAccount.h"
#include "platform/SecretStore.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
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
    void browserSignInThroughGhCli()
    {
        FakeHttpServer server;
        server.route =
            [&](const FakeHttpServer::Request &r) -> std::optional<FakeHttpServer::Response> {
            if (r.path == "/user")
                return r.headers.value("authorization") == "Bearer gho_cli"
                           ? json({{"login", "octo"}})
                           : json({{"message", "Bad credentials"}}, 401);
            return std::nullopt;
        };
        // A stand-in for `gh`: the web login prints its code and URL, `auth token` the token.
        QTemporaryDir tmp;
#ifdef Q_OS_WIN
        const QString gh = tmp.path() + "/gh.cmd";
        const QByteArray script = "@echo off\r\nif \"%2\"==\"token\" (echo gho_cli& exit /b 0)\r\n"
                                  "echo ! One-time code (ABCD-1234) copied to clipboard\r\n"
                                  "echo Open this URL to continue in your web browser: "
                                  "https://github.com/login/device\r\n";
#else
        const QString gh = tmp.path() + "/gh";
        const QByteArray script = "#!/bin/sh\n[ \"$2\" = token ] && { echo gho_cli; exit 0; }\n"
                                  "echo '! One-time code (ABCD-1234) copied to clipboard'\n"
                                  "echo 'Open this URL to continue in your web browser: "
                                  "https://github.com/login/device'\n";
#endif
        QFile f(gh);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(script);
        f.close();
        f.setPermissions(f.permissions() | QFileDevice::ExeOwner);

        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        GitHubAccount account(&nam, &secrets, "", server.baseUrl(), server.baseUrl());
        account.setGhProgram(gh);
        QString opened;
        account.setOpenUrl([&](const QString &url) { opened = url; });
        QVERIFY(account.deviceFlowAvailable());
        account.signIn();
        QTRY_COMPARE(opened, QString("https://github.com/login/device")); // browser opened
        QTRY_COMPARE(account.state(), QString("signedIn"));
        QCOMPARE(account.login(), QString("octo"));
        QVERIFY(secrets.read("github/account").value_or(QString()).contains("gho_cli"));
        account.signOut();
        QCOMPARE(account.state(), QString("signedOut"));
        QVERIFY(!secrets.read("github/account").has_value());
    }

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

    void listsAndClonesRepositories()
    {
        const QString git = QStandardPaths::findExecutable("git");
        if (git.isEmpty())
            QSKIP("git is not installed");
        QTemporaryDir tmp;
        // The "remote": a local repository with one commit.
        const QString src = tmp.path() + "/remote/octo/app.git";
        QDir().mkpath(src);
        auto run = [&](const QStringList &args) {
            QProcess p;
            p.setWorkingDirectory(src);
            p.start(git, QStringList{"-c", "user.name=t", "-c", "user.email=t@t"} + args);
            QVERIFY(p.waitForFinished(30000));
            QCOMPARE(p.exitCode(), 0);
        };
        run({"init", "-q"});
        QFile f(src + "/README.md");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("hi");
        f.close();
        run({"add", "."});
        run({"commit", "-q", "-m", "init"});

        FakeHttpServer server;
        server.route =
            [&](const FakeHttpServer::Request &r) -> std::optional<FakeHttpServer::Response> {
            if (r.path == "/user")
                return json({{"login", "octo"}});
            if (r.path.startsWith("/user/repos"))
                return {
                    {200,
                     {{"Content-Type", "application/json"}},
                     QJsonDocument(QJsonArray{QJsonObject{{"full_name", "octo/app"},
                                                          {"name", "app"},
                                                          {"owner", QJsonObject{{"login", "octo"}}},
                                                          {"private", true},
                                                          {"clone_url", src},
                                                          {"pushed_at", "2026-12-01T10:00:00Z"}}})
                         .toJson()}};
            return std::nullopt;
        };
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        GitHubAccount gh(&nam, &secrets, "", server.baseUrl(), server.baseUrl());
        gh.setCloneRoot(tmp.path() + "/clones");
        gh.useToken("ghp_ok");
        QTRY_COMPARE(gh.state(), QString("signedIn"));
        gh.loadRepos();
        QTRY_COMPARE(gh.repos().size(), 1);
        const QVariantMap repo = gh.repos()[0].toMap();
        QCOMPARE(repo["fullName"].toString(), QString("octo/app"));
        QVERIFY(repo["private"].toBool());
        QVERIFY(!repo["time"].toString().isEmpty());

        QSignalSpy cloned(&gh, &GitHubAccount::cloned);
        gh.cloneRepo("octo/app");
        QCOMPARE(gh.cloning(), QString("octo/app"));
        QTRY_COMPARE_WITH_TIMEOUT(cloned.size(), 1, 30000);
        const QString path = cloned[0][0].toString();
        QCOMPARE(path, tmp.path() + "/clones/app");
        QVERIFY(QFile::exists(path + "/README.md"));
        QVERIFY(gh.cloning().isEmpty());
        QVERIFY(gh.cloneError().isEmpty());
        // The token never lands in the repository's config.
        QFile cfg(path + "/.git/config");
        QVERIFY(cfg.open(QIODevice::ReadOnly));
        QVERIFY(!cfg.readAll().contains("ghp_ok"));

        // Cloned already: it opens, no second copy.
        gh.cloneRepo("octo/app");
        QTRY_COMPARE(cloned.size(), 2);
        QCOMPARE(cloned[1][0].toString(), path);
        // Another repository with the same name gets its own folder.
        QCOMPARE(GitHubAccount::cloneTarget(tmp.path() + "/clones", "app", "other/app"),
                 tmp.path() + "/clones/app-2");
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
        noApp.setGhProgram({});
        QVERIFY(!noApp.deviceFlowAvailable());
        noApp.signIn();
        QCOMPARE(noApp.state(), QString("signedOut"));
    }
};

QTEST_MAIN(TestGitHub)
#include "test_github.moc"
