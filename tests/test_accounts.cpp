#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "app/AccountsController.h"
#include "core/AccountStore.h"
#include "core/Database.h"
#include "providers/claude_cli/CliInfo.h"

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
        QVERIFY(c.addAccount("gemini").isEmpty());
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
};

QTEST_MAIN(TestAccounts)
#include "test_accounts.moc"
