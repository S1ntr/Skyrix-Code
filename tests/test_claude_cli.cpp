#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "providers/claude_cli/ClaudeCliProvider.h"

using namespace skyrix;
using namespace skyrix::claudecli;

namespace {

QByteArray fixture(const QString &path)
{
    QFile f(path);
    f.open(QIODevice::ReadOnly);
    return f.readAll();
}

QList<QByteArray> lines(const QByteArray &text)
{
    QList<QByteArray> out;
    for (const QByteArray &l : text.split('\n'))
        if (!l.trimmed().isEmpty())
            out << l;
    return out;
}

} // namespace

class TestClaudeCli : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    // One turn as `claude -p --output-format stream-json --verbose
    // --include-partial-messages` prints it: two model calls around a Read call.
    static QByteArray turn() { return fixture(QFINDTESTDATA("fixtures/claude_stream_turn.jsonl")); }
    static QString help()
    {
        return QString::fromUtf8(fixture(QFINDTESTDATA("fixtures/claude_help.txt")));
    }

    // Prints the fixture turn, records its arguments and stdin; never touches a real CLI.
    QString fakeCli(const QByteArray &output)
    {
        QFile fx(m_dir.filePath("turn.jsonl"));
        fx.open(QIODevice::WriteOnly);
        fx.write(output);
        fx.close();
#ifdef Q_OS_WIN
        const QString path = m_dir.filePath("fakeclaude.cmd");
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        f.write("@echo off\r\n"
                "echo %*> \"%~dp0args.txt\"\r\n"
                "echo %CLAUDE_CONFIG_DIR%> \"%~dp0env.txt\"\r\n"
                "findstr \"^\" > \"%~dp0stdin.txt\"\r\n"
                "type \"%~dp0turn.jsonl\"\r\n");
#else
        const QString path = m_dir.filePath("fakeclaude.sh");
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        f.write("#!/bin/sh\n"
                "d=$(dirname \"$0\")\n"
                "echo \"$*\" > \"$d/args.txt\"\n"
                "echo \"$CLAUDE_CONFIG_DIR\" > \"$d/env.txt\"\n"
                "cat > \"$d/stdin.txt\"\n"
                "cat \"$d/turn.jsonl\"\n");
        f.setPermissions(f.permissions() | QFileDevice::ExeUser);
#endif
        return path;
    }

    QString readFile(const QString &name)
    {
        QFile f(m_dir.filePath(name));
        f.open(QIODevice::ReadOnly);
        return QString::fromUtf8(f.readAll()).trimmed();
    }

private slots:
    void decodesTurn()
    {
        LineDecoder d;
        QList<AgentEvent> events;
        for (const QByteArray &l : lines(turn()))
            events << d.consume(l);
        QVERIFY(d.finished());
        QVERIFY(!d.failed());
        QCOMPARE(d.sessionId(), QString("cli-1"));
        QCOMPARE(d.stopReason(), QString("end_turn"));

        using T = AgentEvent::Type;
        QCOMPARE(events.first().type, T::MessageStart);
        QCOMPARE(events.last().type, T::MessageStop);
        QCOMPARE(events.last().usage.outputTokens, 20);
        QCOMPARE(events.last().usage.cacheReadTokens, 3);
        // Exactly one stop per model call: intermediate message stops are dropped.
        int stops = 0;
        QStringList text;
        QList<int> textBlocks;
        int toolStops = 0;
        bool sawResult = false;
        for (const AgentEvent &e : events) {
            stops += e.type == T::MessageStop;
            if (e.type == T::TextDelta) {
                text << e.text;
                textBlocks << e.blockIndex;
            }
            if (e.type == T::BlockStop && e.toolId == QLatin1String("tu1")) {
                ++toolStops;
                QCOMPARE(e.toolName, QString("Read"));
                QCOMPARE(e.input.value("file_path").toString(), QString("a.txt"));
            }
            if (e.type == T::ToolResult) {
                sawResult = true;
                QCOMPARE(e.toolId, QString("tu1"));
                QCOMPARE(e.text, QString("hello"));
                QVERIFY(!e.isError);
            }
        }
        QCOMPARE(stops, 1);
        QCOMPARE(text, QStringList({"Reading", "Done"}));
        // Block indexes stay unique across the two model calls.
        QCOMPARE(textBlocks.size(), 2);
        QVERIFY(textBlocks[1] > 1);
        QCOMPARE(toolStops, 2); // partial stream + final message; the UI dedupes by id
        QVERIFY(sawResult);

        const QJsonArray content = d.assistantContent();
        QCOMPARE(content.size(), 3); // nested subagent text is not part of the turn
        QCOMPARE(content[0].toObject().value("text").toString(), QString("Reading"));
        const QJsonObject tool = content[1].toObject();
        QCOMPARE(tool.value("type").toString(), QString("skyrix_tool"));
        QCOMPARE(tool.value("result").toString(), QString("hello"));
        QCOMPARE(tool.value("is_error").toBool(), false);
        QCOMPARE(content[2].toObject().value("text").toString(), QString("Done"));

        const LimitReport l = d.limits();
        QCOMPARE(l.fiveHour, 0.42);
        QCOMPARE(l.weekly, 0.81);
        QCOMPARE(l.fiveHourResets.toSecsSinceEpoch(), 1800000000);
    }

    void reportsDenialsAndErrors()
    {
        LineDecoder d;
        const QList<AgentEvent> ev = d.consume(
            "{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":false,\"usage\":{},"
            "\"permission_denials\":[{\"tool_name\":\"Bash\",\"tool_input\":{\"command\":\"rm -rf "
            "build\"}}]}");
        QCOMPARE(ev.size(), 2);
        QCOMPARE(ev[0].type, AgentEvent::Type::PermissionRequest);
        QCOMPARE(ev[0].text, QString("Bash (rm -rf build)"));
        QCOMPARE(ev[1].type, AgentEvent::Type::MessageStop);

        LineDecoder e;
        const QList<AgentEvent> err =
            e.consume("{\"type\":\"result\",\"subtype\":\"error_max_turns\",\"is_error\":true}");
        QVERIFY(e.failed());
        QCOMPARE(err.last().type, AgentEvent::Type::Error);
        QCOMPARE(err.last().errorType, QString("error_max_turns"));
    }

    void readsHelp()
    {
        QCOMPARE(Provider::aliasesFromHelp(help()), QStringList({"fable", "opus", "sonnet"}));
        QCOMPARE(Provider::effortLevelsFromHelp(help()),
                 QStringList({"low", "medium", "high", "xhigh", "max"}));
        QVERIFY(Provider::aliasesFromHelp("no options").isEmpty());
    }

    void arguments()
    {
        QCOMPARE(Provider::permissionModeFor("ask"), QString("dontAsk"));
        QCOMPARE(Provider::permissionModeFor("auto"), QString("acceptEdits"));
        QCOMPARE(Provider::permissionModeFor("plan"), QString("plan"));
        QCOMPARE(Provider::permissionModeFor("full"), QString("bypassPermissions"));
        QCOMPARE(Provider::cliModel("sub:claude:opus"), QString("opus"));

        ChatRequest r;
        r.model = "sub:claude:opus";
        r.permissionMode = "full";
        r.effort = "high";
        const QStringList fresh = Provider::arguments(r, "uuid-1", false);
        QVERIFY(fresh.contains("--allow-dangerously-skip-permissions"));
        QCOMPARE(fresh.mid(fresh.indexOf("--model"), 2), QStringList({"--model", "opus"}));
        QCOMPARE(fresh.mid(fresh.indexOf("--effort"), 2), QStringList({"--effort", "high"}));
        QCOMPARE(fresh.mid(fresh.indexOf("--session-id"), 2),
                 QStringList({"--session-id", "uuid-1"}));
        r.permissionMode = "ask";
        const QStringList resumed = Provider::arguments(r, "uuid-1", true);
        QVERIFY(!resumed.contains("--allow-dangerously-skip-permissions"));
        QCOMPARE(resumed.mid(resumed.indexOf("--resume"), 2), QStringList({"--resume", "uuid-1"}));
    }

    void promptCarriesEarlierConversation()
    {
        ChatRequest r;
        r.messages = QJsonArray{
            QJsonObject{{"role", "user"}, {"content", "first"}},
            QJsonObject{{"role", "assistant"},
                        {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "answer"}}}}},
            QJsonObject{
                {"role", "user"},
                {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "second"}}}}}};
        QCOMPARE(Provider::promptFor(r, false), QByteArray("second"));
        const QString fresh = QString::fromUtf8(Provider::promptFor(r, true));
        QVERIFY(fresh.contains("User: first"));
        QVERIFY(fresh.contains("Assistant: answer"));
        QVERIFY(fresh.endsWith("second"));
    }

    void streamRunsCliAsAccount()
    {
        AccountRef acc;
        acc.id = "acc-1";
        acc.executable = fakeCli(turn());
        acc.signedIn = true;
        acc.env = QProcessEnvironment::systemEnvironment();
        acc.env.insert("CLAUDE_CONFIG_DIR", QDir::toNativeSeparators(m_dir.filePath("acc-1")));

        QHash<QString, QString> sessions;
        LimitReport reported;
        Provider p;
        p.setAccountSource([acc] { return acc; });
        p.setSessionMap([&](const QString &k) { return sessions.value(k); },
                        [&](const QString &k, const QString &v) { sessions.insert(k, v); });
        p.setLimitSink([&](const LimitReport &l) { reported = l; });
        QVERIFY(p.isConfigured());
        QVERIFY(p.runsOwnTools());

        ChatRequest r;
        r.model = "sub:claude:opus";
        r.permissionMode = "auto";
        r.sessionKey = "s1";
        r.workingDirectory = m_dir.path();
        r.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "hi there"}}};
        ProviderStream *s = p.stream(r, this);
        QSignalSpy finished(s, &ProviderStream::finished);
        QSignalSpy events(s, &ProviderStream::event);
        QVERIFY(finished.wait(15000));
        QCOMPARE(finished.first().at(0).toBool(), true);
        QCOMPARE(finished.first().at(1).toJsonArray().size(), 3);
        QVERIFY(events.size() > 5);

        const QString args = readFile("args.txt");
        QVERIFY(args.contains("--output-format stream-json"));
        QVERIFY(args.contains("--permission-mode acceptEdits"));
        QVERIFY(args.contains("--session-id"));
        QCOMPARE(readFile("stdin.txt"), QString("hi there"));
        QCOMPARE(QDir::cleanPath(QDir::fromNativeSeparators(readFile("env.txt"))),
                 QDir::cleanPath(m_dir.filePath("acc-1")));
        // The CLI's own session id is kept per account and Skyrix session.
        QVERIFY(sessions.value("claude:acc-1:s1").startsWith("cli-1 "));
        QCOMPARE(reported.accountId, QString("acc-1"));
        QCOMPARE(reported.fiveHour, 0.42);

        // Next turn on the same history resumes the CLI session with just the new message.
        const QJsonObject reply{{"role", "assistant"},
                                {"content", finished.first().at(1).toJsonArray()}};
        ChatRequest next = r;
        next.messages.append(reply);
        next.messages.append(QJsonObject{{"role", "user"}, {"content", "and now?"}});
        auto run = [&](const ChatRequest &req) {
            ProviderStream *st = p.stream(req, this);
            QSignalSpy done(st, &ProviderStream::finished);
            const bool ok = done.wait(15000);
            delete st; // as SessionManager does; the CLI process cleans up after itself
            return ok;
        };
        QVERIFY(run(next));
        QVERIFY(readFile("args.txt").contains("--resume cli-1"));
        QCOMPARE(readFile("stdin.txt"), QString("and now?"));

        // A turn of another model in between: fresh CLI session, earlier conversation replayed.
        ChatRequest switched = next;
        switched.messages.append(QJsonObject{
            {"role", "assistant"},
            {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "from the API"}}}}});
        switched.messages.append(QJsonObject{{"role", "user"}, {"content", "third"}});
        QVERIFY(run(switched));
        QVERIFY(readFile("args.txt").contains("--session-id"));
        QVERIFY(readFile("stdin.txt").contains("Assistant: from the API"));

        // Rewind to the first message: the CLI session no longer matches either.
        ChatRequest rewound = r;
        rewound.messages = QJsonArray{r.messages[0], reply,
                                      QJsonObject{{"role", "user"}, {"content", "other way"}}};
        sessions.insert("claude:acc-1:s1",
                        "cli-1 " +
                            Provider::historyKey(switched.messages, switched.messages.size()));
        QVERIFY(run(rewound));
        QVERIFY(readFile("args.txt").contains("--session-id"));
        QVERIFY(readFile("stdin.txt").contains("User: hi there"));
    }

    void failedResumeStartsOver()
    {
        AccountRef acc;
        acc.id = "acc-2";
        acc.executable = fakeCli(QByteArray()); // exits without a line
        acc.signedIn = true;
        acc.env = QProcessEnvironment::systemEnvironment();
        QHash<QString, QString> sessions;
        Provider p;
        p.setAccountSource([acc] { return acc; });
        p.setSessionMap([&](const QString &k) { return sessions.value(k); },
                        [&](const QString &k, const QString &v) { sessions.insert(k, v); });
        ChatRequest r;
        r.model = "sub:claude:opus";
        r.sessionKey = "s2";
        r.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "a"}},
                                QJsonObject{{"role", "assistant"}, {"content", "b"}},
                                QJsonObject{{"role", "user"}, {"content", "c"}}};
        sessions.insert("claude:acc-2:s2", "gone " + Provider::historyKey(r.messages, 2));
        ProviderStream *s = p.stream(r, this);
        QSignalSpy finished(s, &ProviderStream::finished);
        QVERIFY(finished.wait(15000));
        QCOMPARE(finished.first().at(0).toBool(), false);
        QVERIFY(readFile("args.txt").contains("--resume gone"));
        QVERIFY(sessions.value("claude:acc-2:s2").isEmpty());
    }

    void demoNeverRunsTurns()
    {
        AccountRef acc;
        acc.id = "demo";
        acc.executable = fakeCli(turn());
        acc.signedIn = true;
        Provider p;
        p.setAccountSource([acc] { return acc; });
        p.setTurnsDisabled(true);
        QFile::remove(m_dir.filePath("args.txt"));
        ChatRequest r;
        r.model = "sub:claude:opus";
        r.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "x"}}};
        ProviderStream *s = p.stream(r, this);
        QSignalSpy finished(s, &ProviderStream::finished);
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.first().at(0).toBool(), false);
        QVERIFY(!QFile::exists(m_dir.filePath("args.txt")));
    }

    void streamWithoutAccountFails()
    {
        Provider p;
        p.setAccountSource([] { return AccountRef(); });
        QVERIFY(!p.isConfigured());
        ChatRequest r;
        r.model = "sub:claude:opus";
        ProviderStream *s = p.stream(r, this);
        QSignalSpy finished(s, &ProviderStream::finished);
        QSignalSpy events(s, &ProviderStream::event);
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.first().at(0).toBool(), false);
        QCOMPARE(events.first().at(0).value<AgentEvent>().errorType,
                 QString("authentication_error"));
    }
};

QTEST_GUILESS_MAIN(TestClaudeCli)
#include "test_claude_cli.moc"
