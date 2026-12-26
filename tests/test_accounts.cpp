#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <QNetworkAccessManager>

#include "FakeHttpServer.h"
#include "app/AccountsController.h"
#include "core/AccountStore.h"
#include "core/Database.h"
#include "platform/SecretStore.h"
#include "providers/claude_cli/CliInfo.h"
#include "providers/codex_cli/CodexInfo.h"

using namespace skyrix;

// Accounts are driven through a fake CLI that answers like `claude auth …` and
// records the config folder it was given, so no real CLI or account is touched.
class TestAccounts : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    QString fakeCli()
    {
#ifdef Q_OS_WIN
        const QString path = m_dir.filePath("fakeclaude.cmd");
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        f.write(
            "@echo off\r\n"
            "if \"%1\"==\"-p\" ( type \"" +
            QDir::toNativeSeparators(QFINDTESTDATA("fixtures/claude_info.jsonl")).toLocal8Bit() +
            "\" & exit /b 0 )\r\n"
            "if \"%2\"==\"login\" ( echo %CLAUDE_CONFIG_DIR%> "
            "\"%CLAUDE_CONFIG_DIR%\\logged-in\" & exit /b 0 )\r\n"
            "if \"%2\"==\"logout\" ( del \"%CLAUDE_CONFIG_DIR%\\logged-in\" & exit /b 0 )\r\n"
            "if exist \"%CLAUDE_CONFIG_DIR%\\logged-in\" ( echo "
            "{\"loggedIn\":true,\"email\":\"dev@example.com\",\"subscriptionType\":\"max\"} ) "
            "else ( echo {\"loggedIn\":false} )\r\n");
#else
        const QString path = m_dir.filePath("fakeclaude.sh");
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        f.write("#!/bin/sh\n"
                "if [ \"$1\" = -p ]; then cat '" +
                QFINDTESTDATA("fixtures/claude_info.jsonl").toLocal8Bit() +
                "'; exit 0; fi\n"
                "if [ \"$2\" = login ]; then touch \"$CLAUDE_CONFIG_DIR/logged-in\"; exit 0; fi\n"
                "if [ \"$2\" = logout ]; then rm -f \"$CLAUDE_CONFIG_DIR/logged-in\"; exit 0; fi\n"
                "if [ -f \"$CLAUDE_CONFIG_DIR/logged-in\" ]; then echo "
                "'{\"loggedIn\":true,\"email\":\"dev@example.com\",\"subscriptionType\":\"max\"}';"
                " else echo '{\"loggedIn\":false}'; fi\n");
        f.setPermissions(f.permissions() | QFileDevice::ExeUser);
#endif
        return path;
    }

private slots:
    void shorterModelListOnTheSamePlanWaits()
    {
        auto list = [](QStringList values) {
            QJsonArray a;
            for (const QString &v : values)
                a.append(QJsonObject{{"value", v}});
            return a;
        };
        const QString full =
            QString::fromUtf8(QJsonDocument(list({"default", "opus", "fable", "sonnet", "haiku"}))
                                  .toJson(QJsonDocument::Compact));
        QVERIFY(AccountsController::shrunk(full, list({"default", "sonnet", "haiku"})));
        QVERIFY(!AccountsController::shrunk(full,
                                            list({"default", "opus", "fable", "sonnet", "haiku"})));
        // Something new is a real change, not a short answer.
        QVERIFY(!AccountsController::shrunk(full, list({"sonnet", "claude-sonnet-6"})));
        QVERIFY(!AccountsController::shrunk(QString(), list({"sonnet"})));
    }

    void environmentUsesOnlyTheAccountFolder()
    {
        // Variables that would sign the CLI in another way (API key, gateway) are dropped.
        qputenv("ANTHROPIC_API_KEY", "dummy");
        qputenv("ANTHROPIC_BASE_URL", "http://127.0.0.1:1");
        Database db(m_dir.filePath("env.db"), "acc-env");
        AccountsController c(db.connectionName(), m_dir.filePath("data"));
        AgentAccount a{"e1", "claude", "", m_dir.filePath("e1")};
        const QProcessEnvironment env = c.environmentFor(a);
        qunsetenv("ANTHROPIC_API_KEY");
        qunsetenv("ANTHROPIC_BASE_URL");
        QVERIFY(!env.contains("ANTHROPIC_API_KEY"));
        QVERIFY(!env.contains("ANTHROPIC_BASE_URL"));
        QCOMPARE(QDir::cleanPath(QDir::fromNativeSeparators(env.value("CLAUDE_CONFIG_DIR"))),
                 QDir::cleanPath(m_dir.filePath("e1")));
        QVERIFY(env.contains("PATH") || env.contains("Path"));
    }

    // Codex: the app-server's account and plan limits; the 5-hour and weekly windows are
    // told apart by their length.
    void codexAccountAndLimits()
    {
        codexcli::CodexAccountInfo info;
        codexcli::readCodexAccount(
            QJsonDocument::fromJson("{\"account\": {\"type\": \"chatgpt\", \"email\": \"a@b.c\", "
                                    "\"planType\": \"plus\"}}")
                .object(),
            info);
        QVERIFY(info.signedIn);
        QCOMPARE(info.email, QString("a@b.c"));
        QCOMPARE(info.plan, QString("plus"));
        codexcli::readCodexLimits(
            QJsonDocument::fromJson(
                "{\"rateLimits\": {\"primary\": {\"usedPercent\": 42, \"windowDurationMins\": "
                "10080, \"resetsAt\": 1800000000},"
                " \"secondary\": {\"usedPercent\": 7, \"windowDurationMins\": 300}}}")
                .object(),
            info);
        QCOMPARE(info.weekly, 0.42);
        QCOMPARE(info.fiveHour, 0.07);
        QCOMPARE(info.weeklyResets.toSecsSinceEpoch(), 1800000000);
        codexcli::CodexAccountInfo none;
        codexcli::readCodexAccount(QJsonDocument::fromJson("{\"account\": null}").object(), none);
        QVERIFY(!none.signedIn);
        codexcli::CodexAccountInfo key;
        codexcli::readCodexAccount(
            QJsonDocument::fromJson("{\"account\": {\"type\": \"apiKey\"}}").object(), key);
        QVERIFY(key.signedIn);
        QCOMPARE(key.plan, QString("api key"));
    }

    // Each service's account folder reaches its CLI by the variable it reads; Gemini and
    // OpenCode accounts are read from the files their CLI keeps there.
    void otherServicesFoldersAndFiles()
    {
        qputenv("OPENAI_API_KEY", "dummy");
        qputenv("GEMINI_API_KEY", "dummy");
        Database db(m_dir.filePath("other.db"), "acc-other");
        AccountsController c(db.connectionName(), m_dir.filePath("data"));
        const QProcessEnvironment codex =
            c.environmentFor({"x1", "codex", "", m_dir.filePath("x1")});
        const QProcessEnvironment gemini =
            c.environmentFor({"g1", "gemini", "", m_dir.filePath("g1")});
        const QProcessEnvironment open =
            c.environmentFor({"o1", "opencode", "", m_dir.filePath("o1")});
        qunsetenv("OPENAI_API_KEY");
        qunsetenv("GEMINI_API_KEY");
        QCOMPARE(QDir::cleanPath(QDir::fromNativeSeparators(codex.value("CODEX_HOME"))),
                 QDir::cleanPath(m_dir.filePath("x1")));
        QVERIFY(!codex.contains("OPENAI_API_KEY"));
        QCOMPARE(QDir::cleanPath(QDir::fromNativeSeparators(gemini.value("GEMINI_CLI_HOME"))),
                 QDir::cleanPath(m_dir.filePath("g1")));
        QVERIFY(!gemini.contains("GEMINI_API_KEY"));
        QCOMPARE(QDir::cleanPath(QDir::fromNativeSeparators(open.value("XDG_DATA_HOME"))),
                 QDir::cleanPath(m_dir.filePath("o1/data")));

        AccountStore s(db.connectionName());
        AgentAccount g{"g1", "gemini", "", m_dir.filePath("g1")};
        g.createdAt = QDateTime::currentDateTime();
        AgentAccount o{"o1", "opencode", "", m_dir.filePath("o1")};
        o.createdAt = QDateTime::currentDateTime();
        QVERIFY(s.add(g) && s.add(o));
        c.refresh("g1");
        c.refresh("o1");
        QVERIFY(!s.account("g1")->signedIn);
        // OpenCode without an account still runs its free models.
        QVERIFY(s.account("o1")->signedIn);
        QCOMPARE(s.account("o1")->plan, QString("free"));
        for (const QVariant &v : c.services())
            if (v.toMap()["id"] == QLatin1String("opencode"))
                QVERIFY(v.toMap()["loginOptional"].toBool());
        auto write = [](const QString &path, const QByteArray &data) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(data);
        };
        write(m_dir.filePath("g1/.gemini/oauth_creds.json"), "{}");
        write(m_dir.filePath("g1/.gemini/google_accounts.json"),
              "{\"active\": \"me@gmail.com\", \"old\": []}");
        write(m_dir.filePath("o1/data/opencode/auth.json"),
              "{\"opencode-go\": {\"type\": \"api\", \"key\": \"secret\"}}");
        c.refresh("g1");
        c.refresh("o1");
        QVERIFY(s.account("g1")->signedIn);
        QCOMPARE(s.account("g1")->email, QString("me@gmail.com"));
        QVERIFY(s.account("o1")->signedIn);
        QCOMPARE(s.account("o1")->plan, QString("go"));
        for (const QVariant &v : c.services())
            QVERIFY2(v.toMap()["supported"].toBool(), qPrintable(v.toMap()["id"].toString()));
    }

    // Antigravity keeps one sign-in for the whole system: one account, nothing to sign out.
    void antigravityHasOneAccount()
    {
        Database db(m_dir.filePath("agy.db"), "acc-agy");
        AccountsController c(db.connectionName(), m_dir.filePath("data"));
        c.setInfoEnabled(false);
        c.setLoginInNewConsole(false);
        // A path that does not start: the sign-in it would open fails quietly.
        c.setExecutableOverride("antigravity", m_dir.filePath("no-agy.exe"));
        bool single = false;
        for (const QVariant &v : c.services())
            if (v.toMap()["id"] == QLatin1String("antigravity"))
                single = v.toMap()["single"].toBool() && v.toMap()["supported"].toBool();
        QVERIFY(single);
        const QString id = c.addAccount("antigravity");
        QVERIFY(!id.isEmpty());
        QVERIFY(c.addAccount("antigravity").isEmpty());
        c.removeAccount(id);
        QVERIFY(AccountStore(db.connectionName()).accounts("antigravity").isEmpty());
    }

    void emailsCanBeHidden()
    {
        // Fixed-length stars: neither the name, the domain nor their lengths show.
        QCOMPARE(maskEmail("jane.doe@example.com"), QStringLiteral("j*****@e*****.com"));
        QCOMPARE(maskEmail("a@b.co.uk"), QStringLiteral("a*****@b*****.uk"));
        QCOMPARE(maskEmail("not an email"), QStringLiteral("not an email"));
        QCOMPARE(maskEmail(""), QString());
        QCOMPARE(maskEmailsIn("Work (jane@corp.io)"), QStringLiteral("Work (j*****@c*****.io)"));

        Database db(m_dir.filePath("hide.db"), "acc-hide");
        AccountStore s(db.connectionName());
        AgentAccount a{"h1", "claude", "me@home.net", m_dir.filePath("h1")};
        a.createdAt = QDateTime::currentDateTime();
        a.email = "jane.doe@example.com";
        a.active = true;
        QVERIFY(s.add(a));
        {
            AccountsController c(db.connectionName(), m_dir.filePath("data"));
            QVERIFY(!c.hideEmails());
            QCOMPARE(c.activeAccounts()["claude"].toMap()["email"].toString(),
                     QStringLiteral("jane.doe@example.com"));
            QSignalSpy changed(&c, &AccountsController::changed);
            c.setHideEmails(true);
            QCOMPARE(changed.size(), 1);
            const QVariantMap m = c.activeAccounts()["claude"].toMap();
            QCOMPARE(m["email"].toString(), QStringLiteral("j*****@e*****.com"));
            QCOMPARE(m["label"].toString(), QStringLiteral("m*****@h*****.net"));
            QVERIFY(m["editLabel"].toString().isEmpty()); // stars are never saved as the label
            const QVariantMap listed = c.services()[0].toMap()["accounts"].toList()[0].toMap();
            QCOMPARE(listed["email"].toString(), QStringLiteral("j*****@e*****.com"));
        }
        // Remembered.
        AccountsController again(db.connectionName(), m_dir.filePath("data"));
        QVERIFY(again.hideEmails());
    }

    void storeActiveIsExclusive()
    {
        Database db(m_dir.filePath("a.db"), "acc-store");
        AccountStore s(db.connectionName());
        const QDateTime t = QDateTime::currentDateTime();
        AgentAccount a{"a1", "claude", "Work", m_dir.filePath("a1")};
        a.createdAt = t;
        a.active = true;
        AgentAccount b{"a2", "claude", "Home", m_dir.filePath("a2")};
        b.createdAt = t.addSecs(1);
        QVERIFY(s.add(a));
        QVERIFY(s.add(b));
        QCOMPARE(s.active("claude")->id, QString("a1"));
        QVERIFY(s.setActive("a2"));
        QCOMPARE(s.active("claude")->id, QString("a2"));
        QVERIFY(!s.account("a1")->active);
        QCOMPARE(s.accounts("claude").size(), 2);
        QVERIFY(!s.active("codex"));
    }

    // Settings → Advanced: past the threshold the least used fresh account takes over;
    // none under it → one "all used up" notice, nothing switched; off → nothing happens.
    void autoSwitchByUsage()
    {
        Database db(m_dir.filePath("auto.db"), "acc-auto");
        {
            AccountStore s(db.connectionName());
            const QDateTime t = QDateTime::currentDateTime();
            int n = 0;
            for (const char *id : {"w", "h", "x"}) {
                AgentAccount a{id, "claude", id, m_dir.filePath(id)};
                a.createdAt = t.addSecs(n++);
                a.signedIn = true;
                a.active = QByteArray(id) == "w";
                QVERIFY(s.add(a));
            }
            AgentAccount out{"o", "claude", "o", m_dir.filePath("o")}; // signed out: never
            out.createdAt = t.addSecs(9);
            QVERIFY(s.add(out));
        }
        AccountsController c(db.connectionName(), m_dir.filePath("data"));
        c.setInfoEnabled(false);
        QSignalSpy switched(&c, &AccountsController::autoSwitched);
        QSignalSpy exhausted(&c, &AccountsController::autoSwitchExhausted);
        const QDateTime later = QDateTime::currentDateTime().addSecs(3600);
        c.reportUsage("h", 0.40, 0.10, later, later.addDays(3));
        c.reportUsage("x", 0.20, 0.30, later, later.addDays(3));
        c.reportUsage("o", 0.0, 0.0, later, later.addDays(3));

        // Off: past any threshold, nothing changes.
        c.reportUsage("w", 0.97, 0.20, later, later.addDays(3));
        QCOMPARE(c.activeAccount("claude")->id, QString("w"));
        QCOMPARE(switched.count(), 0);

        // On at 90 %: the least used one ("x", 30 %) takes over at once.
        c.setAutoSwitch("claude", true, 90);
        QCOMPARE(c.activeAccount("claude")->id, QString("x"));
        QCOMPARE(switched.count(), 1);
        QCOMPARE(switched[0][3].toString(), QString("x"));
        QCOMPARE(switched[0][4].toString(), QString("fiveHour"));
        QCOMPARE(switched[0][5].toInt(), 97);
        QVERIFY(c.autoSwitch()["claude"].toMap()["enabled"].toBool());
        QCOMPARE(c.autoSwitch()["claude"].toMap()["last"].toMap()["to"].toString(), QString("x"));

        // Under the threshold: stays.
        c.reportUsage("x", 0.85, 0.30, later, later.addDays(3));
        QCOMPARE(c.activeAccount("claude")->id, QString("x"));
        // Over it (weekly): "h" next; "w" is still full.
        c.reportUsage("x", 0.85, 0.93, later, later.addDays(3));
        QCOMPARE(c.activeAccount("claude")->id, QString("h"));
        QCOMPARE(switched.last()[4].toString(), QString("weekly"));

        // "h" fills up too: "x" and "w" are over 85 % (threshold − margin) → notice, once.
        c.reportUsage("x", 0.88, 0.50, later, later.addDays(3));
        c.reportUsage("h", 0.95, 0.20, later.addSecs(-1800), later.addDays(3));
        QCOMPARE(c.activeAccount("claude")->id, QString("h"));
        QCOMPARE(exhausted.count(), 1);
        QCOMPARE(exhausted[0][2].toInt(), 90);
        QVERIFY(!exhausted[0][3].toString().isEmpty()); // when the first one empties again
        c.reportUsage("h", 0.96, 0.20, later.addSecs(-1800), later.addDays(3));
        QCOMPARE(exhausted.count(), 1);
        QVERIFY(c.autoSwitch()["claude"].toMap()["exhausted"].toBool());

        // A window that has reset counts as empty: "w" is free again.
        c.reportUsage("w", 0.97, 0.20, QDateTime::currentDateTime().addSecs(-5), later.addDays(3));
        c.reportUsage("h", 0.97, 0.20, later, later.addDays(3));
        QCOMPARE(c.activeAccount("claude")->id, QString("w"));

        // Remembered; services without usage reports cannot switch.
        AccountsController again(db.connectionName(), m_dir.filePath("data"));
        QCOMPARE(again.autoSwitch()["claude"].toMap()["threshold"].toInt(), 90);
        QVERIFY(again.autoSwitch()["claude"].toMap()["enabled"].toBool());
        QVERIFY(!again.autoSwitch()["gemini"].toMap()["supported"].toBool());
        QVERIFY(again.autoSwitch()["codex"].toMap()["supported"].toBool());
    }

    // The plan's limit ran out mid-turn: the least used other account takes over at once,
    // also one whose usage is not known lately; none left (or switching off) → empty.
    void failOverWhenTheLimitRunsOut()
    {
        Database db(m_dir.filePath("fail.db"), "acc-fail");
        {
            AccountStore s(db.connectionName());
            const QDateTime t = QDateTime::currentDateTime();
            int n = 0;
            for (const char *id : {"a", "b", "c"}) {
                AgentAccount a{id, "claude", id, m_dir.filePath(id)};
                a.createdAt = t.addSecs(n++);
                a.signedIn = true;
                a.active = QByteArray(id) == "a";
                QVERIFY(s.add(a));
            }
        }
        AccountsController c(db.connectionName(), m_dir.filePath("data"));
        c.setInfoEnabled(false);
        QSignalSpy switched(&c, &AccountsController::autoSwitched);
        const QDateTime later = QDateTime::currentDateTime().addSecs(3600);
        c.reportUsage("a", 0.60, 0.10, later, later.addDays(3)); // under any threshold
        c.reportUsage("b", 0.70, 0.20, later, later.addDays(3));
        c.reportUsage("c", 0.30, 0.20, later, later.addDays(3));

        QCOMPARE(c.failOver("claude"), QString()); // switching off: nothing changes
        QCOMPARE(c.activeAccount("claude")->id, QString("a"));

        c.setAutoSwitch("claude", true, 95);
        QCOMPARE(c.failOver("claude"), QString("c"));
        QCOMPARE(c.activeAccount("claude")->id, QString("c"));
        QCOMPARE(switched.count(), 1);
        QCOMPARE(switched[0][5].toInt(), 100);
        // "a" counts as used up now.
        QCOMPARE(c.failOver("claude"), QString("b"));
        QCOMPARE(c.failOver("claude"), QString()); // "a" and "c" are full: none left
        QCOMPARE(c.activeAccount("claude")->id, QString("b"));
    }

    // The user switched while a turn ran on the old account: when that one's limit runs out,
    // the turn goes on with the account that is active already, automatic switching or not.
    void failOverOfATurnOnTheOldAccount()
    {
        Database db(m_dir.filePath("fail2.db"), "acc-fail2");
        {
            AccountStore s(db.connectionName());
            for (const char *id : {"a", "b"}) {
                AgentAccount a{id, "claude", id, m_dir.filePath(id)};
                a.createdAt = QDateTime::currentDateTime();
                a.signedIn = true;
                a.active = QByteArray(id) == "b";
                QVERIFY(s.add(a));
            }
        }
        AccountsController c(db.connectionName(), m_dir.filePath("data"));
        c.setInfoEnabled(false);
        QSignalSpy switched(&c, &AccountsController::autoSwitched);
        const QDateTime later = QDateTime::currentDateTime().addSecs(3600);
        c.reportUsage("a", 0.60, 0.10, later, later.addDays(3));
        c.reportUsage("b", 0.10, 0.10, later, later.addDays(3));
        QCOMPARE(c.failOver("claude", "a"), QString("b"));
        QCOMPARE(c.activeAccount("claude")->id, QString("b"));
        QCOMPARE(switched.count(), 0);
        // The active one itself used up, switching off: nobody takes over.
        QCOMPARE(c.failOver("claude", "b"), QString());
    }

    void addSignInSwitchRemove()
    {
        Database db(m_dir.filePath("b.db"), "acc-ctl");
        AccountsController c(db.connectionName(), m_dir.filePath("data"));
        c.setExecutableOverride("claude", fakeCli());
        c.setLoginInNewConsole(false);

        const QString first = c.addAccount("claude");
        QVERIFY(!first.isEmpty());
        // login → status refresh → signed in with email and plan, first account active.
        QTRY_VERIFY_WITH_TIMEOUT(c.activeAccount("claude") && c.activeAccount("claude")->signedIn,
                                 10000);
        auto acc = c.activeAccount("claude");
        QCOMPARE(acc->email, QString("dev@example.com"));
        QCOMPARE(c.activeAccounts().value("claude").toMap().value("id").toString(), first);
        QVERIFY(!c.activeAccounts().contains("codex"));
        QVERIFY(acc->plan == QString("max") || acc->plan == QString("pro"));
        // Plan limits and models come right after, without any turn.
        QTRY_VERIFY_WITH_TIMEOUT(c.activeAccount("claude")->fiveHour >= 0, 10000);
        acc = c.activeAccount("claude");
        QCOMPARE(acc->fiveHour, 0.84);
        QCOMPARE(acc->weekly, 0.33);
        QCOMPARE(acc->plan, QString("pro"));
        QVERIFY(acc->fiveHourResets.isValid());
        QCOMPARE(c.activeAccounts().value("claude").toMap().value("fiveHour").toDouble(), 0.84);
        const QList<ModelInfo> models = claudecli::InfoRequest::modelsFrom(
            QJsonDocument::fromJson(acc->models.toUtf8()).array(), acc->plan);
        QStringList names;
        for (const ModelInfo &m : models)
            names << m.displayName;
        QCOMPARE(names, QStringList({"Fable 5.2", "Fable 5.1", "Fable 5", "Opus 5.5", "Opus 5",
                                     "Opus 4.8", "Opus 4.7", "Opus 4.6", "Sonnet 5.5", "Sonnet 5",
                                     "Sonnet 4.6", "Haiku 5.5", "Haiku 4.5"}));
        QCOMPARE(models.first().id, QString("sub:claude:fable"));
        QVERIFY(!models.first().note.isEmpty()); // not part of Pro
        QVERIFY(models[3].note.isEmpty());
        QVERIFY(!models.last().supportsEffort);
        // A window that has reset starts empty again.
        c.reportUsage(first, 0.9, -1, QDateTime::currentDateTime().addSecs(-60), {});
        QCOMPARE(c.activeAccounts().value("claude").toMap().value("fiveHour").toDouble(), 0.0);
        // Warnings at 80 and 95 %, once per crossing; a reset window starts over.
        QSignalSpy warned(&c, &AccountsController::limitWarning);
        const QDateTime later = QDateTime::currentDateTime().addSecs(3600);
        c.reportUsage(first, 0.5, -1, later, {});
        QCOMPARE(warned.count(), 0);
        c.reportUsage(first, 0.85, -1, later, {});
        c.reportUsage(first, 0.9, -1, later, {});
        QCOMPARE(warned.count(), 1);
        QCOMPARE(warned.last().at(1).toString(), QString("fiveHour"));
        QCOMPARE(warned.last().at(2).toInt(), 80);
        c.reportUsage(first, 0.97, 0.81, later, later.addDays(3));
        QCOMPARE(warned.count(), 3);
        QCOMPARE(warned.at(1).at(2).toInt(), 95);
        QCOMPARE(warned.at(2).at(1).toString(), QString("weekly"));
        QCOMPARE(AccountsController::crossedLevel(-1, 0.96), 95);
        QCOMPARE(AccountsController::crossedLevel(0.96, 0.99), 0);
        QVERIFY(QDir(acc->configDir).exists());
        QVERIFY(acc->configDir.startsWith(QDir::cleanPath(m_dir.filePath("data/accounts/claude"))));

        // Each account gets its own folder; the CLI saw it through CLAUDE_CONFIG_DIR.
        const QString second = c.addAccount("claude");
        QTRY_VERIFY_WITH_TIMEOUT(
            QFile::exists(m_dir.filePath("data/accounts/claude/" + second + "/logged-in")), 10000);
        QCOMPARE(c.activeAccount("claude")->id, first); // adding does not switch

        QSignalSpy switched(&c, &AccountsController::activeChanged);
        c.setActive(second);
        QCOMPARE(switched.count(), 1);
        QCOMPARE(c.activeAccount("claude")->id, second);
        QCOMPARE(c.environmentFor(*c.activeAccount("claude")).value("CLAUDE_CONFIG_DIR"),
                 QDir::toNativeSeparators(m_dir.filePath("data/accounts/claude/" + second)));

        c.rename(second, "  Home Max ");
        QCOMPARE(c.services()[0].toMap()["accounts"].toList()[1].toMap()["label"].toString(),
                 QString("Home Max"));

        // Removing the active account signs it out, deletes its folder, activates the other.
        QTRY_VERIFY_WITH_TIMEOUT(
            c.services()[0].toMap()["accounts"].toList()[1].toMap()["busy"].toString().isEmpty(),
            10000);
        c.removeAccount(second);
        QTRY_VERIFY_WITH_TIMEOUT(!QDir(m_dir.filePath("data/accounts/claude/" + second)).exists(),
                                 10000);
        QCOMPARE(c.activeAccount("claude")->id, first);
        QCOMPARE(c.services()[0].toMap()["accounts"].toList().size(), 1);

        // Unsupported or missing CLIs cannot get accounts.
        QVERIFY(c.addAccount("no-such-service").isEmpty());
    }

    void contextDetailFromCliResponse()
    {
        // Trimmed get_context_usage response of Claude Code 2.1 (no messages category).
        const QByteArray json =
            QString(
                "{'categories':[{'id':'system_prompt','name':'System prompt','tokens':3000,"
                "'kind':'used'},{'id':'system_tools_deferred','name':'System tools (deferred)',"
                "'tokens':20000,'isDeferred':true,'kind':'deferred'},{'id':'autocompact_buffer',"
                "'name':'Autocompact buffer','tokens':33000,'kind':'buffer'},{'id':'free_space',"
                "'name':'Free space','tokens':900000,'kind':'free'}],"
                "'maxTokens':1000000,'autoCompactThreshold':967000,'isAutoCompactEnabled':true,"
                "'messageBreakdown':{'userMessageTokens':100,'assistantMessageTokens':400},"
                "'memoryFiles':[{'path':'C:\\\\Users\\\\me\\\\proj\\\\CLAUDE.md','type':'Project',"
                "'tokens':50}],'mcpTools':[{'name':'a','serverName':'s','tokens':5},"
                "{'name':'b','serverName':'s','tokens':9}]}")
                .replace('\'', '"')
                .toUtf8();
        const QVariantMap d =
            claudecli::ContextProbe::detailFrom(QJsonDocument::fromJson(json).object());
        QCOMPARE(d["window"].toLongLong(), 1000000);
        QCOMPARE(d["compactAt"].toLongLong(), 967000);
        QCOMPARE(d["total"].toLongLong(), 3500); // system prompt + messages
        const QVariantList cats = d["categories"].toList();
        QCOMPARE(cats[0].toMap()["id"].toString(), QString("messages"));
        QCOMPARE(cats[0].toMap()["tokens"].toLongLong(), 500);
        QCOMPARE(cats[2].toMap()["kind"].toString(), QString("deferred"));
        QCOMPARE(cats.last().toMap()["tokens"].toLongLong(), 899500); // free less messages
        const QVariantMap groups = d["groups"].toMap();
        QCOMPARE(groups["memory"].toList()[0].toMap()["name"].toString(), QString("CLAUDE.md"));
        QCOMPARE(groups["mcp"].toList()[0].toMap()["name"].toString(),
                 QString("b")); // biggest first
        QVERIFY(claudecli::ContextProbe::detailFrom({}).isEmpty());
    }

    // OpenCode Go: the limits come from its usage endpoint, asked with the key the user saved.
    void openCodeGoLimits()
    {
        Database db(m_dir.filePath("go.db"), "acc-go");
        FakeHttpServer server;
        QNetworkAccessManager nam;
        InMemorySecretStore secrets;
        AgentAccount a;
        a.id = "go-1";
        a.service = "opencode";
        a.plan = "go";
        a.configDir = m_dir.filePath("go");
        a.signedIn = a.active = true;
        a.createdAt = QDateTime::currentDateTime();
        QVERIFY(AccountStore(db.connectionName()).add(a));
        AccountsController c(db.connectionName(), m_dir.filePath("data"));
        c.setLimitsSource(&nam, &secrets, server.baseUrl());
        const auto active = [&c] { return c.activeAccounts()["opencode"].toMap(); };
        QVERIFY(!active()["limitsKey"].toBool());
        QCOMPARE(active()["fiveHour"].toDouble(), -1.0);

        server.enqueue(
            {200,
             {{"Content-Type", "application/json"}},
             R"({"rolling":{"status":"ok","percent":12,"resetsAt":"2099-01-01T00:00:00Z"},
                            "weekly":{"status":"rate-limited","percent":99,
                                      "resetsAt":"2099-01-02T00:00:00Z"},
                            "monthly":{"status":"ok","percent":40.5,
                                       "resetsAt":"2099-01-03T00:00:00Z"}})"});
        QCOMPARE(c.setLimitsKey("go-1", " go-key "), QString());
        QTRY_COMPARE(active()["fiveHour"].toDouble(), 0.12);
        QCOMPARE(active()["weekly"].toDouble(), 1.0);
        QCOMPARE(active()["monthly"].toDouble(), 0.405);
        QCOMPARE(server.requests().first().path, "/inference/go/v1/usage");
        QCOMPARE(server.requests().first().headers["authorization"], "Bearer go-key");

        server.enqueue({401, {}, "{}"});
        QCOMPARE(c.setLimitsKey("go-1", "wrong"), QString());
        QTRY_VERIFY(!active()["limitsError"].toString().isEmpty());
        QCOMPARE(active()["fiveHour"].toDouble(), -1.0); // the old key's figures are gone

        QCOMPARE(c.setLimitsKey("go-1", ""), QString());
        QVERIFY(!active()["limitsKey"].toBool());
        QVERIFY(!secrets.read("opencode-go/go-1").has_value());
        QVERIFY(!c.setLimitsKey("nobody", "k").isEmpty());
    }
};

QTEST_MAIN(TestAccounts)
#include "test_accounts.moc"
