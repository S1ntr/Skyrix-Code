#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

#include "core/Hooks.h"

using namespace skyrix;

class TestHooks : public QObject {
    Q_OBJECT

    // JSON written with single quotes (moc does not read raw string literals).
    static QByteArray q(const char *json) { return QByteArray(json).replace('\'', '"'); }
    static QJsonObject settings(const QByteArray &json)
    {
        return QJsonDocument::fromJson(json).object();
    }

private slots:
    void parsesClaudeCodeSettings()
    {
        const auto hooks = parseHooks(
            settings(q("{'hooks':{'PreToolUse':[{'matcher':'Bash|Edit','hooks':[{'type':'command',"
                       "'command':'check.sh','timeout':5}]}],"
                       "'Stop':[{'hooks':[{'type':'command','command':'lint'}]}],"
                       "'Unknown':[{'hooks':[{'type':'command','command':'x'}]}]}}")),
            "project", "s.json");
        QCOMPARE(hooks.size(), 2);
        QCOMPARE(hooks[0].event, QStringLiteral("PreToolUse"));
        QCOMPARE(hooks[0].matcher, QStringLiteral("Bash|Edit"));
        QCOMPARE(hooks[0].timeoutSec, 5);
        QCOMPARE(hooks[1].event, QStringLiteral("Stop"));
        QCOMPARE(hooks[1].timeoutSec, 60);
    }

    void matchesNativeAndClaudeNames()
    {
        HookCommand h;
        h.event = "PreToolUse";
        h.matcher = "Bash|Edit";
        QVERIFY(hookMatches(h, "PreToolUse", "shell"));     // = Bash
        QVERIFY(hookMatches(h, "PreToolUse", "edit_file")); // = Edit
        QVERIFY(!hookMatches(h, "PreToolUse", "read_file"));
        QVERIFY(!hookMatches(h, "PostToolUse", "shell"));
        h.matcher = "";
        QVERIFY(hookMatches(h, "PreToolUse", "anything"));
        h.matcher = "mcp__github__.*";
        QVERIFY(hookMatches(h, "PreToolUse", "mcp__github__create_issue"));
        QCOMPARE(hookToolInput("read_file", {{"path", "a.cpp"}})["file_path"].toString(),
                 QStringLiteral("a.cpp"));
    }

    void interpretsExitCodesAndJson()
    {
        HookOutcome o = interpretHook("PreToolUse", 2, {}, "no secrets", false);
        QVERIFY(o.block);
        QCOMPARE(o.reason, QStringLiteral("no secrets"));
        o = interpretHook("PreToolUse", 0,
                          q("{'hookSpecificOutput':{'permissionDecision':'allow'}}"), {}, false);
        QVERIFY(!o.block);
        QCOMPARE(o.decision, QStringLiteral("allow"));
        o = interpretHook("PostToolUse", 0, q("{'decision':'block','reason':'fix lint'}"), {},
                          false);
        QVERIFY(o.block);
        QCOMPARE(o.reason, QStringLiteral("fix lint"));
        o = interpretHook("UserPromptSubmit", 0, "Today is a holiday.", {}, false);
        QCOMPARE(o.context, QStringLiteral("Today is a holiday."));
        o = interpretHook("PreToolUse", 1, {}, "oops", false);
        QVERIFY(!o.block);
        QCOMPARE(o.error, QStringLiteral("oops"));
        QVERIFY(!interpretHook("Stop", 0, {}, {}, true).error.isEmpty());
    }

    void combinesDenyFirst()
    {
        HookOutcome allow, ask, deny;
        allow.decision = "allow";
        ask.decision = "ask";
        deny.decision = "deny";
        deny.block = true;
        deny.reason = "nope";
        QCOMPARE(combineHooks({allow, ask}).decision, QStringLiteral("ask"));
        const HookOutcome c = combineHooks({allow, deny, ask});
        QVERIFY(c.block);
        QCOMPARE(c.decision, QStringLiteral("deny"));
        QCOMPARE(c.reason, QStringLiteral("nope"));
    }

    void projectFingerprintChangesWithTheCommands()
    {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath(".skyrix"));
        QFile f(dir.filePath(".skyrix/settings.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(q("{'hooks':{'Stop':[{'hooks':[{'type':'command','command':'a'}]}]}}"));
        f.close();
        const auto one = loadHooks(dir.path(), {});
        QCOMPARE(one.size(), 1);
        QCOMPARE(one[0].scope, QStringLiteral("project"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(q("{'hooks':{'Stop':[{'hooks':[{'type':'command','command':'b'}]}]}}"));
        f.close();
        QVERIFY(hooksFingerprint(one) != hooksFingerprint(loadHooks(dir.path(), {})));
    }

    void settingsForTheCliSkipItsOwnFiles()
    {
        QTemporaryDir dir;
        auto write = [&](const QString &rel, const QByteArray &json) {
            QDir().mkpath(QFileInfo(dir.filePath(rel)).path());
            QFile f(dir.filePath(rel));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(json);
        };
        write(
            ".skyrix/settings.json",
            q("{'hooks':{'PreToolUse':[{'matcher':'Bash','hooks':[{'type':'command','command':'a',"
              "'timeout':5}]}]}}"));
        write(".claude/settings.json",
              q("{'hooks':{'Stop':[{'hooks':[{'type':'command','command':'claude-own'}]}]}}"));
        write("user/settings.json",
              q("{'hooks':{'PreToolUse':[{'matcher':'Bash','hooks':[{'type':'command','command':'u'"
                "}]}],"
                "'Stop':[{'hooks':[{'type':'command','command':'done'}]}]}}"));
        const auto all = loadHooks(dir.path(), dir.filePath("user/settings.json"));
        QCOMPARE(all.size(), 4);
        const QJsonObject s = hooksSettingsForCli(all, dir.path());
        const QJsonObject events = s["hooks"].toObject();
        // One Bash group with both commands, the user's Stop hook, not .claude's own.
        const QJsonArray pre = events["PreToolUse"].toArray();
        QCOMPARE(pre.size(), 1);
        QCOMPARE(pre[0].toObject()["matcher"].toString(), QStringLiteral("Bash"));
        const QJsonArray cmds = pre[0].toObject()["hooks"].toArray();
        QCOMPARE(cmds.size(), 2);
        QCOMPARE(cmds[0].toObject()["command"].toString(), QStringLiteral("a"));
        QCOMPARE(cmds[0].toObject()["timeout"].toInt(), 5);
        QCOMPARE(cmds[0].toObject()["type"].toString(), QStringLiteral("command"));
        QCOMPARE(cmds[1].toObject()["command"].toString(), QStringLiteral("u"));
        const QJsonArray stop = events["Stop"].toArray();
        QCOMPARE(stop.size(), 1);
        QVERIFY(!stop[0].toObject().contains("matcher"));
        QCOMPARE(stop[0].toObject()["hooks"].toArray().size(), 1);
        QCOMPARE(stop[0].toObject()["hooks"].toArray()[0].toObject()["command"].toString(),
                 QStringLiteral("done"));
        // The same format the native agent reads.
        QCOMPARE(parseHooks(s, "user", "x").size(), 3);
        QVERIFY(hooksSettingsForCli({}, dir.path()).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestHooks)
#include "test_hooks.moc"
