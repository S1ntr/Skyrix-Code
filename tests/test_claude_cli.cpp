#include <QElapsedTimer>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "providers/claude_cli/ClaudeCliProvider.h"
#include "providers/claude_cli/PermissionBridge.h"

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
                // The first line only: the input stays open (stream-json).
                "setlocal EnableDelayedExpansion\r\n"
                "set /p line=\r\n"
                "echo(!line!> \"%~dp0stdin.txt\"\r\n"
                "type \"%~dp0turn.jsonl\"\r\n");
#else
        const QString path = m_dir.filePath("fakeclaude.sh");
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        f.write("#!/bin/sh\n"
                "d=$(dirname \"$0\")\n"
                "echo \"$*\" > \"$d/args.txt\"\n"
                "echo \"$CLAUDE_CONFIG_DIR\" > \"$d/env.txt\"\n"
                "head -n 1 > \"$d/stdin.txt\"\n"
                "cat \"$d/turn.jsonl\"\n");
        f.setPermissions(f.permissions() | QFileDevice::ExeUser);
#endif
        return path;
    }

    // A running CLI as kept from the turn before: the first line it reads (the interrupt)
    // it answers with the stopped turn's result, the second (the new message) with its
    // echo and a whole turn. Then it stays until it is killed.
    CliProcess *startKeptCli()
    {
        const QByteArray stale =
            R"({"type":"result","subtype":"error_during_execution","is_error":true,"usage":{}})";
        const QByteArray init =
            R"({"type":"system","subtype":"init","session_id":"s1","model":"m"})";
        const QByteArray done =
            R"({"type":"result","subtype":"success","is_error":false,"result":"4","usage":{}})";
        auto *cli = new CliProcess;
#ifdef Q_OS_WIN
        const QString path = m_dir.filePath("keptclaude.cmd");
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            return nullptr;
        f.write("@echo off\r\nsetlocal EnableDelayedExpansion\r\nset /p line=\r\necho " + stale +
                "\r\nset /p line=\r\necho {\"isReplay\":true,!line:~1!\r\necho " + init +
                "\r\necho " + done + "\r\nset /p line=\r\n");
#else
        const QString path = m_dir.filePath("keptclaude.sh");
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            return nullptr;
        f.write("#!/bin/sh\nread -r line\necho '" + stale +
                "'\nread -r line\nprintf '{\"isReplay\":true,%s\\n' \"${line#?}\"\necho '" + init +
                "'\necho '" + done + "'\nread -r line\n");
        f.setPermissions(f.permissions() | QFileDevice::ExeUser);
#endif
        f.close();
        cli->proc.start(path, QStringList());
        if (!cli->proc.waitForStarted(10000)) {
            delete cli;
            return nullptr;
        }
        return cli;
    }

    // The prompt of the user message the fake CLI read (stream-json input).
    QString sentPrompt()
    {
        const QJsonObject line = QJsonDocument::fromJson(readFile("stdin.txt").toUtf8()).object();
        if (line.value("type").toString() != QLatin1String("user"))
            return QStringLiteral("<not a user message: %1>").arg(readFile("stdin.txt"));
        return line.value("message").toObject().value("content").toString();
    }

    QString readFile(const QString &name)
    {
        QFile f(m_dir.filePath(name));
        f.open(QIODevice::ReadOnly);
        return QString::fromUtf8(f.readAll()).trimmed();
    }

    // Minimal MCP-over-HTTP client for the bridge tests.
    static void send(QTcpSocket &s, const QString &path, const QJsonObject &msg)
    {
        const QByteArray body = QJsonDocument(msg).toJson(QJsonDocument::Compact);
        s.write("POST " + path.toLatin1() +
                " HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\n"
                "Accept: application/json, text/event-stream\r\nContent-Length: " +
                QByteArray::number(body.size()) + "\r\n\r\n" + body);
    }
    static bool readHttp(QTcpSocket &s, int &status, QByteArray &body, int timeoutMs = 3000)
    {
        static QByteArray pending;
        QElapsedTimer t;
        t.start();
        do {
            pending += s.readAll();
            const qsizetype he = pending.indexOf("\r\n\r\n");
            if (he >= 0) {
                qsizetype length = 0;
                const qsizetype cl = pending.indexOf("Content-Length: ");
                if (cl >= 0 && cl < he)
                    length = pending.mid(cl + 16, pending.indexOf('\r', cl) - cl - 16).toLongLong();
                if (pending.size() >= he + 4 + length) {
                    status = pending.mid(9, 3).toInt();
                    body = pending.mid(he + 4, length);
                    pending.remove(0, he + 4 + length);
                    return true;
                }
            }
            QTest::qWait(10);
        } while (t.elapsed() < timeoutMs);
        return false;
    }
    static QJsonObject json(const QByteArray &b) { return QJsonDocument::fromJson(b).object(); }
    static QJsonObject call(int id, const QString &tool, const QJsonObject &input,
                            const QString &useId)
    {
        QJsonObject args{{"tool_name", tool}, {"input", input}};
        if (!useId.isEmpty())
            args.insert("tool_use_id", useId);
        return {{"jsonrpc", "2.0"},
                {"id", id},
                {"method", "tools/call"},
                {"params", QJsonObject{{"name", "approve"}, {"arguments", args}}}};
    }
    // The decision inside a tools/call result: one text block holding JSON.
    static QJsonObject decision(const QByteArray &body)
    {
        const QJsonArray content = json(body)["result"].toObject()["content"].toArray();
        if (content.size() != 1 ||
            content[0].toObject()["type"].toString() != QLatin1String("text"))
            return {};
        return json(content[0].toObject()["text"].toString().toUtf8());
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

    void reportsContextOfTheLatestCallAndTheWindow()
    {
        LineDecoder d;
        // Two model calls in one turn: the context is the latest call's input + cache, not
        // the turn's totals; the window comes from the per-model usage of the result.
        // Each call reports its context as it comes, so the meter follows the turn.
        const QList<AgentEvent> first =
            d.consume(R"({"type":"assistant","message":{"id":"m1","model":"claude-opus-5-5",)"
                      R"("content":[],"usage":{"input_tokens":10,"cache_read_input_tokens":20000,)"
                      R"("cache_creation_input_tokens":500,"output_tokens":1}}})");
        QCOMPARE(first.size(), 1);
        QCOMPARE(first[0].type, AgentEvent::Type::ContextUpdate);
        QCOMPARE(first[0].usage.inputTokens, 10 + 20000 + 500);
        QCOMPARE(first[0].contextWindow, 0);
        d.consume(R"({"type":"assistant","message":{"id":"m2","model":"claude-opus-5-5",)"
                  R"("content":[],"usage":{"input_tokens":30,"cache_read_input_tokens":20500,)"
                  R"("cache_creation_input_tokens":900,"output_tokens":1}}})");
        const QList<AgentEvent> ev = d.consume(
            R"({"type":"result","subtype":"success","is_error":false,)"
            R"("usage":{"input_tokens":40,"cache_read_input_tokens":40500,"output_tokens":800},)"
            R"("modelUsage":{"claude-opus-5-5":{"inputTokens":40,"contextWindow":200000,)"
            R"("maxOutputTokens":64000}}})");
        QCOMPARE(ev.size(), 2);
        QCOMPARE(ev[0].type, AgentEvent::Type::ContextUpdate);
        QCOMPARE(ev[0].usage.inputTokens, 30 + 20500 + 900);
        QCOMPARE(ev[0].contextWindow, 200000);
        QCOMPARE(ev[0].model, QStringLiteral("claude-opus-5-5"));
        QCOMPARE(ev[1].type, AgentEvent::Type::MessageStop);
        QCOMPARE(ev[1].usage.cacheReadTokens, 40500); // totals stay for usage statistics

        // No per-model usage and no assistant usage: nothing to report.
        LineDecoder e;
        const QList<AgentEvent> none =
            e.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QCOMPARE(none.size(), 1);
        QCOMPARE(none[0].type, AgentEvent::Type::MessageStop);
    }

    void reportsContextAtTheStartOfEachCall()
    {
        // The partial stream's message_start already tells what the call read: an
        // interrupted turn (no result) still leaves the meter with a figure.
        LineDecoder d;
        const QList<AgentEvent> ev = d.consume(
            R"({"type":"stream_event","parent_tool_use_id":null,"event":{"type":"message_start",)"
            R"("message":{"id":"m1","model":"claude-opus-5-5","content":[],)"
            R"("usage":{"input_tokens":5,"cache_read_input_tokens":41000,)"
            R"("cache_creation_input_tokens":300,"output_tokens":1}}}})");
        QList<AgentEvent> context;
        for (const AgentEvent &e : ev)
            if (e.type == AgentEvent::Type::ContextUpdate)
                context << e;
        QCOMPARE(context.size(), 1);
        QCOMPARE(context[0].usage.inputTokens, 5 + 41000 + 300);
        QCOMPARE(context[0].model, QStringLiteral("claude-opus-5-5"));
        // The same figure again in the final assistant message: not reported twice.
        const QList<AgentEvent> again =
            d.consume(R"({"type":"assistant","message":{"id":"m1","model":"claude-opus-5-5",)"
                      R"("content":[],"usage":{"input_tokens":5,"cache_read_input_tokens":41000,)"
                      R"("cache_creation_input_tokens":300,"output_tokens":1}}})");
        for (const AgentEvent &e : again)
            QVERIFY(e.type != AgentEvent::Type::ContextUpdate);
        // A subagent's calls are not the main context.
        const QList<AgentEvent> nested = d.consume(
            R"({"type":"stream_event","parent_tool_use_id":"tu9","event":{"type":"message_start",)"
            R"("message":{"id":"m9","model":"claude-haiku-5-5","content":[],)"
            R"("usage":{"input_tokens":900,"output_tokens":1}}}})");
        QVERIFY(nested.isEmpty());
    }

    void reportsProgressWhileTheModelIsQuiet()
    {
        // Hidden thinking streams no text, and the CLI retries a stalled call by itself: the
        // status line shows both instead of an unchanging "Thinking".
        using T = AgentEvent::Type;
        LineDecoder d;
        QList<AgentEvent> ev = d.consume(
            R"({"type":"system","subtype":"status","status":"requesting","session_id":"s"})");
        QCOMPARE(ev.size(), 1);
        QCOMPARE(ev[0].type, T::Requesting);

        ev = d.consume(R"({"type":"system","subtype":"thinking_tokens","estimated_tokens":1250,)"
                       R"("estimated_tokens_delta":100,"session_id":"s"})");
        QCOMPARE(ev.size(), 1);
        QCOMPARE(ev[0].type, T::ThinkingProgress);
        QCOMPARE(ev[0].usage.outputTokens, 1250);

        ev = d.consume(R"({"type":"system","subtype":"api_retry","attempt":2,"max_retries":10,)"
                       R"("retry_delay_ms":1200,"error_status":null,"error":"unknown",)"
                       R"("no_response":{"waited_ms":300000,"retry_wait_ms":1200}})");
        QCOMPARE(ev.size(), 1);
        QCOMPARE(ev[0].type, T::Retrying);
        QCOMPARE(ev[0].attempt, 2);
        QCOMPARE(ev[0].maxAttempts, 10);
        QCOMPARE(ev[0].delayMs, 1200);
        QCOMPARE(ev[0].waitedMs, 300000);
        QCOMPARE(ev[0].text, QString("unknown"));

        ev = d.consume(R"({"type":"system","subtype":"api_retry","attempt":1,"max_retries":10,)"
                       R"("retry_delay_ms":500,"error_status":529,"error":"server_error"})");
        QCOMPARE(ev.size(), 1);
        QCOMPARE(ev[0].waitedMs, 0);
        QCOMPARE(ev[0].text, QString("529 server_error"));

        // A subagent's progress stays inside its tool call.
        ev = d.consume(R"({"type":"system","subtype":"thinking_tokens","estimated_tokens":50,)"
                       R"("parent_tool_use_id":"toolu_1"})");
        QVERIFY(ev.isEmpty());
        QVERIFY(!d.finished());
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

    // The plan's limit runs out: Claude Code refuses the request and answers with a message
    // of its own; the turn fails as "usage_limit" (not stored as an answer) and the window
    // counts as full.
    void reportsUsedUpPlanLimit()
    {
        LineDecoder d;
        d.consume("{\"type\":\"rate_limit_event\",\"rate_limit_info\":{\"status\":\"rejected\","
                  "\"resetsAt\":1796767800,\"rateLimitType\":\"five_hour\"}}");
        QVERIFY(d.limitHit());
        d.consume("{\"type\":\"assistant\",\"error\":\"rate_limit\",\"message\":{\"model\":"
                  "\"<synthetic>\",\"role\":\"assistant\",\"content\":[{\"type\":\"text\","
                  "\"text\":\"You've hit your 5-hour limit · resets 11:10pm (Europe/Prague)\"}]}}");
        const QList<AgentEvent> ev = d.consume(
            "{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":true,\"result\":"
            "\"You've hit your 5-hour limit · resets 11:10pm (Europe/Prague)\",\"usage\":{}}");
        QVERIFY(d.failed());
        QCOMPARE(ev.last().type, AgentEvent::Type::Error);
        QCOMPARE(ev.last().errorType, QString("usage_limit"));
        QVERIFY(ev.last().text.contains("5-hour limit"));
        QVERIFY(d.assistantContent().isEmpty());
        QCOMPARE(d.limits().fiveHour, 1.0);
        QVERIFY(d.limits().fiveHourResets.isValid());

        // Only the result says so (older CLI wording, no event before it).
        LineDecoder e;
        const QList<AgentEvent> old =
            e.consume("{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":true,\"result\":"
                      "\"Claude AI usage limit reached|1796767800\"}");
        QCOMPARE(old.last().errorType, QString("usage_limit"));
        QCOMPARE(e.limits().fiveHour, 1.0);

        // Other failures stay what they are; an answer that mentions limits is an answer.
        QVERIFY(!LineDecoder::isUsageLimitText("Rate limits of the GitHub API apply here."));
        LineDecoder f;
        f.consume(
            "{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":false,"
            "\"result\":\"You've hit your limit of three retries in the script.\",\"usage\":{}}");
        QVERIFY(!f.failed());
    }

    // A background command outlives the first `result`: the turn stays open, the CLI is
    // told when it ends and answers again; both answers belong to the turn.
    void waitsForBackgroundTasks()
    {
        LineDecoder d;
        d.consume(R"({"type":"system","subtype":"init","session_id":"s1","model":"m"})");
        d.consume(R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":"t1",)"
                  R"("name":"Bash","input":{"command":"build","run_in_background":true}}]}})");
        const QString changed = R"({"type":"system","subtype":"background_tasks_changed","tasks":)"
                                R"([{"task_id":"b1","description":"Build the installer"}]})";
        const QList<AgentEvent> listed = d.consume(changed.toUtf8());
        QCOMPARE(listed.size(), 1); // announced here alone when a command moved there later
        QCOMPARE(listed[0].type, AgentEvent::Type::TaskSpawned);
        QCOMPARE(listed[0].text, QString("Build the installer"));
        QVERIFY(d.consume(changed.toUtf8()).isEmpty());
        const QList<AgentEvent> started = d.consume(
            R"({"type":"system","subtype":"task_started","task_id":"b1","tool_use_id":"t1",)"
            R"("description":"Build the installer","is_backgrounded":true})");
        QCOMPARE(started.size(), 1);
        QCOMPARE(started[0].type, AgentEvent::Type::TaskSpawned);
        d.consume(R"({"type":"user","message":{"content":[{"type":"tool_result",)"
                  R"("tool_use_id":"t1","content":"Command running in background"}]}})");
        d.consume(
            R"({"type":"assistant","message":{"content":[{"type":"text","text":"started"}]}})");

        const QList<AgentEvent> first =
            d.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QVERIFY(!d.finished());
        QVERIFY(d.waiting());
        QCOMPARE(first.last().type, AgentEvent::Type::MessageStop);
        QCOMPARE(first.last().stopReason, QString("background_wait"));
        QCOMPARE(first.last().text, QString("Build the installer"));

        const QList<AgentEvent> done = d.consume(
            R"({"type":"system","subtype":"task_notification","task_id":"b1","tool_use_id":"t1",)"
            R"("status":"completed","summary":"Background command finished"})");
        QCOMPARE(done.size(), 1);
        QCOMPARE(done[0].type, AgentEvent::Type::TaskFinished);
        QVERIFY(!done[0].isError);
        d.consume(R"({"type":"system","subtype":"background_tasks_changed","tasks":[]})");
        d.consume(R"({"type":"system","subtype":"init","session_id":"s1","model":"m"})");
        QVERIFY(!d.waiting());
        d.consume(R"({"type":"assistant","message":{"content":[{"type":"text","text":"built"}]}})");
        d.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QVERIFY(d.finished());
        QVERIFY(!d.failed());

        const QJsonArray content = d.assistantContent();
        QCOMPARE(content.size(), 3); // the tool call, "started", "built"
        QCOMPARE(content[2].toObject().value("text").toString(), QString("built"));
    }

    // A conversation resumed after its background work was cut off: the CLI first tells the
    // agent about that, with a result of its own. It must not end the user's turn.
    void newsOfCutOffTasksDoNotEndTheTurn()
    {
        LineDecoder d;
        d.setOwnMessage("own-1");
        d.consume(R"({"type":"system","subtype":"task_notification","task_id":"b1",)"
                  R"("status":"killed","summary":"stopped"})");
        d.consume(R"({"type":"system","subtype":"init","session_id":"s1","model":"m"})");
        d.consume(R"({"type":"result","subtype":"success","is_error":false,"num_turns":0,)"
                  R"("origin":{"kind":"task-notification"},"usage":{}})");
        QVERIFY(!d.finished());
        QVERIFY(!d.taken());
        d.consume(R"({"type":"user","uuid":"own-1","isReplay":true,)"
                  R"("message":{"role":"user","content":"go on"}})");
        QVERIFY(d.taken());
        d.consume(R"({"type":"assistant","message":{"content":[{"type":"text","text":"on"}]}})");
        d.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QVERIFY(d.finished());
        QVERIFY(!d.failed());
        QCOMPARE(d.assistantContent().size(), 1);
    }

    // The user writes into a running turn: its echo cuts the turn in two, and a result that
    // comes before the agent has read it does not end the turn.
    void messageIntoARunningTurn()
    {
        const QJsonArray text{QJsonObject{{"type", "text"}, {"text", "also this"}}};
        LineDecoder d;
        d.setOwnMessage("own-1");
        d.consume(R"({"type":"system","subtype":"init","session_id":"s1","model":"m"})");
        d.consume(R"({"type":"user","uuid":"own-1","isReplay":true,"message":{"content":"a"}})");
        d.consume(R"({"type":"assistant","message":{"content":[{"type":"text","text":"one"}]}})");
        d.expectSteer("st-1", text);
        QVERIFY(d.steersPending());
        d.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QVERIFY(!d.finished());
        const QList<AgentEvent> read = d.consume(
            R"({"type":"user","uuid":"st-1","isReplay":true,"message":{"content":"also this"}})");
        QCOMPARE(read.size(), 1);
        QCOMPARE(read[0].type, AgentEvent::Type::MessageTaken);
        QCOMPARE(read[0].toolId, QString("st-1"));
        QCOMPARE(read[0].input["content"].toArray().size(), 1);
        QVERIFY(!d.steersPending());
        d.consume(R"({"type":"assistant","message":{"content":[{"type":"text","text":"two"}]}})");
        d.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QVERIFY(d.finished());
        QCOMPARE(d.assistantContent().size(), 1);
        QCOMPARE(d.assistantContent()[0].toObject()["text"].toString(), QString("two"));
        QCOMPARE(d.earlier().size(), 2);
        QCOMPARE(d.earlier()[0].toObject()["role"].toString(), QString("assistant"));
        QCOMPARE(d.earlier()[1].toObject()["content"].toArray(), text);
    }

    // What a CLI conversation still has to be told, for every way a turn can be cut off.
    void continuationAfterACutOffTurn()
    {
        const auto msg = [](const char *role, const QStringList &texts) {
            QJsonArray c;
            for (const QString &t : texts)
                c.append(QJsonObject{{"type", "text"}, {"text", t}});
            return QJsonObject{{"role", role}, {"content", c}};
        };
        const QJsonObject q1 = msg("user", {"first"}), a1 = msg("assistant", {"done"});
        const QJsonObject q2 = msg("user", {"second"}), half = msg("assistant", {"half"});
        const QString asked = Provider::historyKey({q1, a1, q2}, 3); // it holds "second"
        const auto next = [](const QJsonArray &m, const QString &h, bool partial,
                             const QString &note = {}) {
            const auto r = Provider::continuation(m, h, partial, note);
            return r ? QString::fromUtf8(*r) : QStringLiteral("<fresh>");
        };
        // A whole turn, then a new message.
        QCOMPARE(next({q1, a1, q2}, Provider::historyKey({q1, a1}, 2), false), QString("second"));
        // Stopped with something shown, then a new message.
        QCOMPARE(next({q1, a1, q2, half, msg("user", {"third"})}, asked, true), QString("third"));
        // Another account goes on by itself: only the note is new.
        QCOMPARE(next({q1, a1, q2, half}, asked, true, "go on"), QString("go on"));
        // Stopped before it showed anything: both messages of the user are one here.
        QCOMPARE(next({q1, a1, msg("user", {"second", "third"})}, asked, true), QString("third"));
        // Retry: the request itself is known; it goes on from where it was.
        const QString again = next({q1, a1, q2}, asked, true, "go on");
        QVERIFY2(again.startsWith("go on") && again.contains("second"), qPrintable(again));
        // Rewound meanwhile: not the same conversation.
        QCOMPARE(next({q1, msg("user", {"other"})}, asked, true), QString("<fresh>"));
        QCOMPARE(next({q1, a1, q2}, {}, true), QString("<fresh>"));
    }

    // Where a background command writes its output comes with the call's result.
    void reportsBackgroundOutputFile()
    {
        LineDecoder d;
        d.consume(R"({"type":"system","subtype":"init","session_id":"s1","model":"m"})");
        const QList<AgentEvent> ev = d.consume(
            R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1",)"
            R"("content":"Command running in background with ID: b1."}]},)"
            R"("tool_use_result":{"backgroundTaskId":"b1","backgroundOutputPath":"C:/tmp/b1.output"}})");
        QCOMPARE(ev.size(), 2);
        QCOMPARE(ev[0].type, AgentEvent::Type::ToolResult);
        QCOMPARE(ev[1].type, AgentEvent::Type::TaskOutputFile);
        QCOMPARE(ev[1].taskId, QString("b1"));
        QCOMPARE(ev[1].toolId, QString("t1"));
        QCOMPARE(ev[1].path, QString("C:/tmp/b1.output"));
    }

    // What a file edit changed is kept with the call, by the file's line numbers.
    void keepsTheEditsPatch()
    {
        LineDecoder d;
        d.consume(R"({"type":"system","subtype":"init","session_id":"s1","model":"m"})");
        d.consume(
            R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":"t1",)"
            R"("name":"Edit","input":{"file_path":"a.cpp","old_string":"y","new_string":"z"}}]}})");
        const QList<AgentEvent> ev = d.consume(
            R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1",)"
            R"("content":"updated"}]},"tool_use_result":{"filePath":"a.cpp","originalFile":"y",)"
            R"("structuredPatch":[{"oldStart":7,"oldLines":1,"newStart":7,"newLines":1,)"
            R"("lines":["-y","+z"]}]}})");
        QCOMPARE(ev.size(), 1);
        QCOMPARE(ev[0].input["structuredPatch"].toArray().size(), 1);
        QVERIFY(!ev[0].input.contains("originalFile"));
        const QJsonObject tool = d.assistantContent()[0].toObject();
        QCOMPARE(tool["patch"].toArray()[0].toObject()["oldStart"].toInt(), 7);
    }

    // A turn sent to a CLI process that kept running (its background tasks): the end of
    // the turn before (an interrupted answer, its result) is not this turn's; news about
    // the tasks is.
    void skipsTheTurnBeforeUntilItsMessageEchoes()
    {
        LineDecoder d;
        d.setTasks({{"b1", "Build"}});
        d.expectReplay("u-2");
        QVERIFY(d.consume(R"({"type":"assistant","message":{"content":[{"type":"text",)"
                          R"("text":"half an essay"}]}})")
                    .isEmpty());
        QVERIFY(d.consume(R"({"type":"result","subtype":"error_during_execution","usage":{}})")
                    .isEmpty());
        QVERIFY(!d.finished());
        // Another message's echo is not ours.
        QVERIFY(d.consume(R"({"type":"user","isReplay":true,"uuid":"u-1","message":)"
                          R"({"role":"user","content":"earlier"}})")
                    .isEmpty());
        const QList<AgentEvent> news = d.consume(
            R"({"type":"system","subtype":"task_notification","task_id":"b1","status":"completed",)"
            R"("summary":"Build finished"})");
        QCOMPARE(news.size(), 1);
        QCOMPARE(news[0].type, AgentEvent::Type::TaskFinished);
        QCOMPARE(news[0].taskId, QString("b1"));
        QVERIFY(d.tasks().isEmpty());
        QVERIFY(d.consume(R"({"type":"user","isReplay":true,"uuid":"u-2","message":)"
                          R"({"role":"user","content":"and now?"}})")
                    .isEmpty());
        d.consume(R"({"type":"system","subtype":"init","session_id":"s1","model":"m"})");
        const QList<AgentEvent> text =
            d.consume(R"({"type":"assistant","message":{"content":[{"type":"text","text":"4"}]}})");
        QVERIFY(text.isEmpty()); // text comes from the partial stream; stored below
        d.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QVERIFY(d.finished());
        QVERIFY(!d.failed());
        QCOMPARE(d.assistantContent().size(), 1);
        QCOMPARE(d.assistantContent()[0].toObject().value("text").toString(), QString("4"));
    }

    // The CLI may echo the message on receipt, before the end of the turn it stopped: that
    // result is not this turn's end (else the turn ends empty and the agent looks stopped).
    void resultBeforeTheTurnBeginsIsHeld()
    {
        LineDecoder d;
        d.expectReplay("u-2");
        d.consume(R"({"type":"user","isReplay":true,"uuid":"u-2","message":)"
                  R"({"role":"user","content":"and now?"}})");
        d.consume(R"({"type":"result","subtype":"error_during_execution","usage":{}})");
        QVERIFY(!d.finished());
        QVERIFY(d.holdingResult());
        d.consume(R"({"type":"system","subtype":"init","session_id":"s1","model":"m"})");
        QVERIFY(!d.holdingResult()); // it was the stopped turn's
        d.consume(R"({"type":"assistant","message":{"content":[{"type":"text","text":"4"}]}})");
        d.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QVERIFY(d.finished());
        QVERIFY(!d.failed());
        QCOMPARE(d.assistantContent()[0].toObject().value("text").toString(), QString("4"));

        // No turn follows: the held result ends this one after all.
        LineDecoder e;
        e.expectReplay("u-3");
        e.consume(R"({"type":"user","isReplay":true,"uuid":"u-3","message":)"
                  R"({"role":"user","content":"hi"}})");
        e.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QVERIFY(!e.finished());
        e.releaseHeldResult();
        QVERIFY(e.finished());
        QVERIFY(!e.holdingResult());

        // A fresh process (no replay expected) ends on its result as before.
        LineDecoder f;
        f.consume(R"({"type":"result","subtype":"success","is_error":false,"usage":{}})");
        QVERIFY(f.finished());
    }

    // The message as the CLI reads it (stream-json input).
    void userLineIsStreamJson()
    {
        const QJsonObject o =
            QJsonDocument::fromJson(Stream::userLine("hi \"there\"\nnext", "u-9")).object();
        QCOMPARE(o.value("type").toString(), QString("user"));
        QCOMPARE(o.value("uuid").toString(), QString("u-9"));
        QCOMPARE(o.value("message").toObject().value("content").toString(),
                 QString("hi \"there\"\nnext"));
        QVERIFY(Stream::userLine("x", "u").endsWith('\n'));
        QCOMPARE(Stream::userLine("x", "u").count('\n'), 1);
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
        QCOMPARE(fresh.mid(fresh.indexOf("--input-format"), 2),
                 QStringList({"--input-format", "stream-json"}));
        QVERIFY(fresh.contains("--replay-user-messages"));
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
        r.settingsJson = "{}";  // Skyrix's hooks go to the CLI as --settings <file>
        r.mcpConfigJson = "{}"; // the user's servers as --mcp-config <file>
        ProviderStream *s = p.stream(r, this);
        QSignalSpy finished(s, &ProviderStream::finished);
        QSignalSpy events(s, &ProviderStream::event);
        QVERIFY(finished.wait(15000));
        QCOMPARE(finished.first().at(0).toBool(), true);
        QCOMPARE(finished.first().at(1).toJsonArray().size(), 3);
        QVERIFY(events.size() > 5);

        const QString args = readFile("args.txt");
        QVERIFY(args.contains("--settings"));
        QVERIFY(args.contains("skyrix-settings-"));
        QVERIFY(args.contains("--mcp-config"));
        QVERIFY(args.contains("skyrix-servers-"));
        QVERIFY(args.contains("--output-format stream-json"));
        QVERIFY(args.contains("--permission-mode acceptEdits"));
        QVERIFY(args.contains("--session-id"));
        QCOMPARE(sentPrompt(), QString("hi there"));
        QCOMPARE(QDir::cleanPath(QDir::fromNativeSeparators(readFile("env.txt"))),
                 QDir::cleanPath(m_dir.filePath("acc-1")));
        // The CLI's own session id is kept per account and Skyrix session.
        QVERIFY(sessions.value("claude:acc-1:s1").startsWith("cli-1 "));
        // And for the session whichever account ran it, to carry over after a switch.
        const QJsonObject last =
            QJsonDocument::fromJson(sessions.value("claude:last:s1").toUtf8()).object();
        QCOMPARE(last["account"].toString(), QString("acc-1"));
        QCOMPARE(last["session"].toString(), QString("cli-1"));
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
        QCOMPARE(sentPrompt(), QString("and now?"));

        // A turn of another model in between: fresh CLI session, earlier conversation replayed.
        ChatRequest switched = next;
        switched.messages.append(QJsonObject{
            {"role", "assistant"},
            {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "from the API"}}}}});
        switched.messages.append(QJsonObject{{"role", "user"}, {"content", "third"}});
        QVERIFY(run(switched));
        QVERIFY(readFile("args.txt").contains("--session-id"));
        QVERIFY(sentPrompt().contains("Assistant: from the API"));

        // Rewind to the first message: the CLI session no longer matches either.
        ChatRequest rewound = r;
        rewound.messages = QJsonArray{r.messages[0], reply,
                                      QJsonObject{{"role", "user"}, {"content", "other way"}}};
        sessions.insert("claude:acc-1:s1",
                        "cli-1 " +
                            Provider::historyKey(switched.messages, switched.messages.size()));
        QVERIFY(run(rewound));
        QVERIFY(readFile("args.txt").contains("--session-id"));
        QVERIFY(sentPrompt().contains("User: hi there"));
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

    // A turn stopped midway is in the CLI's session and before the next message in Skyrix's
    // history: the next turn resumes the session past it.
    void resumesPastAStoppedTurn()
    {
        AccountRef acc;
        acc.id = "acc-3";
        acc.executable = fakeCli(QByteArray());
        acc.signedIn = true;
        acc.env = QProcessEnvironment::systemEnvironment();
        QHash<QString, QString> sessions;
        Provider p;
        p.setAccountSource([acc] { return acc; });
        p.setSessionMap([&](const QString &k) { return sessions.value(k); },
                        [&](const QString &k, const QString &v) { sessions.insert(k, v); });
        ChatRequest r;
        r.model = "sub:claude:opus";
        r.sessionKey = "s3";
        r.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "long task"}},
                                QJsonObject{{"role", "assistant"}, {"content", "half of it"}},
                                QJsonObject{{"role", "user"}, {"content", "urgent"}}};
        sessions.insert("claude:acc-3:s3",
                        "cli-7 " + Provider::historyKey(r.messages, 1) + " partial");
        ProviderStream *s = p.stream(r, this);
        QSignalSpy finished(s, &ProviderStream::finished);
        QVERIFY(finished.wait(15000));
        QVERIFY(readFile("args.txt").contains("--resume cli-7"));
        QCOMPARE(sentPrompt(), QString("urgent"));
        delete s;
    }

    // Switching the Claude account in a session carries the CLI conversation to the new
    // account's folder and resumes it there: the whole context stays, not a text summary.
    void accountSwitchCarriesTheConversation()
    {
        const QString from = m_dir.filePath("carry-a"), to = m_dir.filePath("carry-b");
        const QString project = QStringLiteral("/projects/C--work-app/");
        QVERIFY(QDir().mkpath(from + project + "cli-9/subagents"));
        auto write = [](const QString &path, const QByteArray &data) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(data);
        };
        write(from + project + "cli-9.jsonl", "{\"type\":\"user\"}\n");
        write(from + project + "cli-9/subagents/agent-1.jsonl", "{}\n");
        QVERIFY(!Provider::carrySession(from, to, "missing"));
        QVERIFY(!Provider::carrySession(from, from, "cli-9"));

        AccountRef acc;
        acc.id = "acc-b";
        acc.executable = fakeCli(QByteArray());
        acc.signedIn = true;
        acc.env = QProcessEnvironment::systemEnvironment();
        acc.env.insert("CLAUDE_CONFIG_DIR", to);
        QHash<QString, QString> sessions;
        Provider p;
        p.setAccountSource([acc] { return acc; });
        p.setSessionMap([&](const QString &k) { return sessions.value(k); },
                        [&](const QString &k, const QString &v) { sessions.insert(k, v); });
        ChatRequest r;
        r.model = "sub:claude:opus";
        r.sessionKey = "s9";
        r.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "a"}},
                                QJsonObject{{"role", "assistant"}, {"content", "b"}},
                                QJsonObject{{"role", "user"}, {"content", "go on"}}};
        const auto last = [&](const QString &history) {
            return QString::fromUtf8(QJsonDocument(QJsonObject{{"account", "acc-a"},
                                                               {"dir", from},
                                                               {"session", "cli-9"},
                                                               {"history", history},
                                                               {"partial", false}})
                                         .toJson(QJsonDocument::Compact));
        };
        // History changed since (a rewind): nothing is carried, a fresh session starts.
        sessions.insert("claude:last:s9", last(Provider::historyKey(r.messages, 1)));
        auto run = [&] {
            ProviderStream *st = p.stream(r, this);
            QSignalSpy done(st, &ProviderStream::finished);
            const bool ok = done.wait(15000);
            delete st;
            return ok;
        };
        QVERIFY(run());
        QVERIFY(readFile("args.txt").contains("--session-id"));
        QVERIFY(!QFile::exists(to + project + "cli-9.jsonl"));

        sessions.insert("claude:last:s9", last(Provider::historyKey(r.messages, 2)));
        QVERIFY(run());
        QVERIFY(readFile("args.txt").contains("--resume cli-9"));
        QCOMPARE(sentPrompt(), QString("go on"));
        QVERIFY(QFile::exists(to + project + "cli-9.jsonl"));
        QVERIFY(QFile::exists(to + project + "cli-9/subagents/agent-1.jsonl"));
    }

    void bridgeSpeaksMcpAndWaitsForTheUser()
    {
        PermissionBridge bridge;
        QVERIFY(bridge.listen());
        const QJsonObject cfg = QJsonDocument::fromJson(bridge.mcpConfig().toUtf8()).object();
        const QJsonObject server = cfg["mcpServers"].toObject()["skyrix"].toObject();
        QCOMPARE(server["type"].toString(), QString("http"));
        const QUrl url(server["url"].toString());
        QCOMPARE(url.host(), QString("127.0.0.1"));
        QCOMPARE(PermissionBridge::toolName(), QString("mcp__skyrix__approve"));

        QTcpSocket sock;
        sock.connectToHost(QHostAddress::LocalHost, quint16(url.port()));
        QVERIFY(sock.waitForConnected(3000));
        const QString path = url.path();
        int status = 0;
        QByteArray body;

        send(sock, "/mcp/wrong", {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}});
        QVERIFY(readHttp(sock, status, body));
        QCOMPARE(status, 404); // wrong secret

        send(sock, path,
             {{"jsonrpc", "2.0"},
              {"id", 1},
              {"method", "initialize"},
              {"params", QJsonObject{{"protocolVersion", "2025-06-18"}}}});
        QVERIFY(readHttp(sock, status, body));
        QCOMPARE(status, 200);
        QCOMPARE(json(body)["result"].toObject()["protocolVersion"].toString(),
                 QString("2025-06-18"));

        send(sock, path, {{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}});
        QVERIFY(readHttp(sock, status, body));
        QCOMPARE(status, 202);

        send(sock, path, {{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}});
        QVERIFY(readHttp(sock, status, body));
        QCOMPARE(
            json(body)["result"].toObject()["tools"].toArray()[0].toObject()["name"].toString(),
            QString("approve"));

        // The call waits until the user answers.
        QSignalSpy asked(&bridge, &PermissionBridge::requested);
        send(sock, path, call(3, "Bash", QJsonObject{{"command", "ls"}}, "tu9"));
        QTRY_COMPARE(asked.size(), 1);
        QCOMPARE(asked[0][1].toString(), QString("Bash"));
        QCOMPARE(asked[0][2].toJsonObject()["command"].toString(), QString("ls"));
        QCOMPARE(asked[0][3].toString(), QString("tu9"));
        QVERIFY(!readHttp(sock, status, body, 150)); // still open
        bridge.respond(asked[0][0].toString(), true);
        QVERIFY(readHttp(sock, status, body));
        const QJsonObject allow = decision(body);
        QCOMPARE(allow["behavior"].toString(), QString("allow"));
        QCOMPARE(allow["updatedInput"].toObject()["command"].toString(), QString("ls"));

        // Still open when the turn ends: denied with the reason.
        send(sock, path, call(4, "Write", QJsonObject{{"file_path", "a"}}, {}));
        QTRY_COMPARE(asked.size(), 2);
        QCOMPARE(bridge.pendingCount(), 1);
        bridge.denyAll("ended");
        QVERIFY(readHttp(sock, status, body));
        const QJsonObject deny = decision(body);
        QCOMPARE(deny["behavior"].toString(), QString("deny"));
        QCOMPARE(deny["message"].toString(), QString("ended"));
        QCOMPARE(bridge.pendingCount(), 0);
    }

    void bridgeServesSkyrixTools()
    {
        PermissionBridge bridge;
        bridge.setHostTools({{"send_to_main", "Sends a message.", QJsonObject{{"type", "object"}}},
                             {"agent", "Delegates.", QJsonObject{{"type", "object"}}, true}});
        QVERIFY(bridge.listen());
        QCOMPARE(PermissionBridge::hostToolName("send_to_main"),
                 QString("mcp__skyrix__send_to_main"));
        const QUrl url(QJsonDocument::fromJson(bridge.mcpConfig().toUtf8())
                           .object()["mcpServers"]
                           .toObject()["skyrix"]
                           .toObject()["url"]
                           .toString());
        QTcpSocket sock;
        sock.connectToHost(QHostAddress::LocalHost, quint16(url.port()));
        QVERIFY(sock.waitForConnected(3000));
        int status = 0;
        QByteArray body;
        send(sock, url.path(), {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}});
        QVERIFY(readHttp(sock, status, body));
        const QJsonArray tools = json(body)["result"].toObject()["tools"].toArray();
        QCOMPARE(tools.size(), 3);
        QCOMPARE(tools[1].toObject()["name"].toString(), QString("send_to_main"));
        QVERIFY(!tools[1].toObject().contains("annotations"));
        // Claude Code only runs calls side by side that say so: subagents start together.
        QVERIFY(tools[2].toObject()["annotations"].toObject()["readOnlyHint"].toBool());

        // A call runs in Skyrix; the answer is the tool's result.
        QSignalSpy called(&bridge, &PermissionBridge::toolCalled);
        send(sock, url.path(),
             {{"jsonrpc", "2.0"},
              {"id", 2},
              {"method", "tools/call"},
              {"params", QJsonObject{{"name", "send_to_main"},
                                     {"arguments", QJsonObject{{"message", "hi"}}},
                                     {"_meta", QJsonObject{{"claudecode/toolUseId", "tu9"}}}}}});
        QTRY_COMPARE(called.size(), 1);
        QCOMPARE(called[0][1].toString(), QString("send_to_main"));
        QCOMPARE(called[0][2].toJsonObject()["message"].toString(), QString("hi"));
        QCOMPARE(called[0][3].toString(), QString("tu9"));
        bridge.answerTool(called[0][0].toString(), "Delivered.", false);
        QVERIFY(readHttp(sock, status, body));
        const QJsonObject result = json(body)["result"].toObject();
        QCOMPARE(result["content"].toArray()[0].toObject()["text"].toString(),
                 QString("Delivered."));
        QVERIFY(!result["isError"].toBool());
    }

    void bridgeConfigIsAPrivateFile()
    {
        QString path;
        {
            PermissionBridge bridge;
            QVERIFY(bridge.listen());
            path = bridge.writeConfigFile();
            QVERIFY(!path.isEmpty());
            QFile f(path);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(QString::fromUtf8(f.readAll()), bridge.mcpConfig());
            QVERIFY(f.permissions().testFlag(QFileDevice::ReadOwner));
#ifndef Q_OS_WIN
            QVERIFY(!f.permissions().testFlag(QFileDevice::ReadOther));
#endif
        }
        QVERIFY(!QFile::exists(path)); // removed with the bridge
    }

    void askModeUsesTheBridge()
    {
        ChatRequest r;
        r.model = "sub:claude:opus";
        r.permissionMode = "ask";
        const QStringList bridged = Provider::arguments(r, "u", false, "{\"mcpServers\":{}}");
        QCOMPARE(bridged.mid(bridged.indexOf("--permission-mode"), 2),
                 QStringList({"--permission-mode", "manual"}));
        QCOMPARE(bridged.mid(bridged.indexOf("--permission-prompt-tool"), 2),
                 QStringList({"--permission-prompt-tool", "mcp__skyrix__approve"}));
        QVERIFY(bridged.contains("--mcp-config"));
        // Without a bridge Ask refuses and reports.
        const QStringList plain = Provider::arguments(r, "u", false);
        QCOMPARE(plain.mid(plain.indexOf("--permission-mode"), 2),
                 QStringList({"--permission-mode", "dontAsk"}));
        QVERIFY(!plain.contains("--permission-prompt-tool"));
        // Auto-edit: edits pass, commands come to the user.
        r.permissionMode = "auto";
        const QStringList autoArgs = Provider::arguments(r, "u", false, "cfg.json");
        QCOMPARE(autoArgs.mid(autoArgs.indexOf("--permission-mode"), 2),
                 QStringList({"--permission-mode", "acceptEdits"}));
        QVERIFY(autoArgs.contains("--permission-prompt-tool"));
        // Plan: the plan (ExitPlanMode) comes to the user; the CLI stays in plan mode.
        r.permissionMode = "plan";
        const QStringList planArgs = Provider::arguments(r, "u", false, "cfg.json");
        QVERIFY(planArgs.contains("--permission-prompt-tool"));
        QCOMPARE(planArgs.mid(planArgs.indexOf("--permission-mode"), 2),
                 QStringList({"--permission-mode", "plan"}));
        // Full auto never uses it.
        r.permissionMode = "full";
        QVERIFY(
            !Provider::arguments(r, "u", false, "cfg.json").contains("--permission-prompt-tool"));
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

    // "Send now" while the agent works and a background task runs: the next turn takes the
    // running process, which prints the stopped turn's result before the new message is
    // written. That end is not the new turn's (it used to end it: the process was given
    // away and start() crashed on it, or the message was never sent).
    void keptProcessMayFinishTheStoppedTurnBeforeTheNextStarts_data()
    {
        QTest::addColumn<bool>("withTask");
        QTest::newRow("background task running") << true;
        QTest::newRow("no task left") << false;
    }
    void keptProcessMayFinishTheStoppedTurnBeforeTheNextStarts()
    {
        QFETCH(bool, withTask);
        QPointer<CliProcess> cli = startKeptCli();
        QVERIFY(cli);
        if (withTask)
            cli->tasks.insert("b1", "Build");
        CliProcess *given = nullptr;
        Stream s(AccountRef(), {}, "and now?", m_dir.path(), {}, {}, nullptr, cli);
        s.setKeeper([&given](CliProcess *c) { given = c; });
        QSignalSpy finished(&s, &ProviderStream::finished);
        QSignalSpy read(&cli->proc, &QProcess::readyReadStandardOutput);
        cli->writeLine({{"type", "control_request"}}); // the interrupt
        QTRY_VERIFY_WITH_TIMEOUT(!read.isEmpty(), 10000);
        QTest::qWait(50);
        QCOMPARE(finished.size(), 0);
        QVERIFY(!given);
        s.start();
        QTRY_VERIFY_WITH_TIMEOUT(s.waitingForBackground() || !finished.isEmpty(), 10000);
        if (withTask) {
            s.yieldTurn(); // answered; the task runs on
            QCOMPARE(given, cli.data());
        }
        QCOMPARE(finished.size(), 1);
        QVERIFY(finished.first().at(0).toBool());
        if (given)
            given->release(0);
    }

    // Stopped in the moment between a turn's creation and its start: nothing is started.
    void stoppedBeforeItStarts()
    {
        AccountRef acc;
        acc.id = "acc1";
        acc.executable = fakeCli(turn());
        acc.signedIn = true;
        QFile::remove(m_dir.filePath("args.txt"));
        Stream s(acc, {"x"}, "hi", m_dir.path(), {}, {}, nullptr);
        QSignalSpy finished(&s, &ProviderStream::finished);
        s.cancel();
        s.start();
        QTest::qWait(200);
        QCOMPARE(finished.size(), 1);
        QVERIFY(!QFile::exists(m_dir.filePath("args.txt")));
    }

    // The real CLI (only with SKYRIX_TEST_REAL_CLI=1: it spends a little of the signed-in
    // plan). A command the agent leaves running in the background outlives the turn: the
    // next message goes to the same process, is answered while the command still runs,
    // and the command then ends there, reported to the second turn.
    void realCliKeepsBackgroundWorkAcrossTurns()
    {
        if (qEnvironmentVariable("SKYRIX_TEST_REAL_CLI") != QLatin1String("1"))
            QSKIP("set SKYRIX_TEST_REAL_CLI=1 to run it with the real, signed-in claude");
        AccountRef acc;
        acc.id = "real";
        acc.executable = QStandardPaths::findExecutable("claude");
        QVERIFY(!acc.executable.isEmpty());
        acc.signedIn = true;
        acc.env = QProcessEnvironment::systemEnvironment();
        QHash<QString, QString> sessions;
        Provider p;
        p.setAccountSource([acc] { return acc; });
        p.setSessionMap([&](const QString &k) { return sessions.value(k); },
                        [&](const QString &k, const QString &v) { sessions.insert(k, v); });
        QTemporaryDir work;
        ChatRequest r;
        r.model = "sub:claude:haiku";
        r.permissionMode = "full";
        r.sessionKey = "real-bg";
        r.workingDirectory = work.path();
        r.messages = QJsonArray{QJsonObject{
            {"role", "user"},
            {"content", "Use the Bash tool with run_in_background=true to run exactly: "
                        "sleep 30; echo marker-done . Then reply only with the word started "
                        "and end your turn without waiting."}}};
        ProviderStream *first = p.stream(r, this);
        QSignalSpy firstDone(first, &ProviderStream::finished);
        QTRY_VERIFY_WITH_TIMEOUT(first->waitingForBackground(), 120000);
        QVERIFY(first->keepsBackgroundWork());
        first->yieldTurn(); // the user wrote again
        QCOMPARE(firstDone.size(), 1);
        QVERIFY(firstDone.first().at(0).toBool());

        r.messages.append(
            QJsonObject{{"role", "assistant"}, {"content", firstDone.first().at(1).toJsonArray()}});
        r.messages.append(QJsonObject{
            {"role", "user"},
            {"content", "Reply only with the number 4. Do not touch the background command."}});
        ProviderStream *second = p.stream(r, this);
        bool ended = false;
        connect(second, &ProviderStream::event, this, [&ended](const AgentEvent &ev) {
            if (ev.type == AgentEvent::Type::TaskFinished && !ev.isError)
                ended = true;
        });
        QSignalSpy secondDone(second, &ProviderStream::finished);
        // Answered while the command runs on (the same process still has it).
        QTRY_VERIFY_WITH_TIMEOUT(second->waitingForBackground() || !secondDone.isEmpty(), 120000);
        QVERIFY2(secondDone.isEmpty(), "the background command ended with the first turn");
        QVERIFY(secondDone.wait(120000));
        QVERIFY(secondDone.first().at(0).toBool());
        QVERIFY(ended);
    }

    // Real CLI too: a message sent now, while the agent still writes, stops only its turn;
    // the command it left running runs on and the next turn is answered by the same process.
    void realCliSendNowKeepsBackgroundWork()
    {
        if (qEnvironmentVariable("SKYRIX_TEST_REAL_CLI") != QLatin1String("1"))
            QSKIP("set SKYRIX_TEST_REAL_CLI=1 to run it with the real, signed-in claude");
        AccountRef acc;
        acc.id = "real";
        acc.executable = QStandardPaths::findExecutable("claude");
        acc.signedIn = true;
        acc.env = QProcessEnvironment::systemEnvironment();
        QHash<QString, QString> sessions;
        Provider p;
        p.setAccountSource([acc] { return acc; });
        p.setSessionMap([&](const QString &k) { return sessions.value(k); },
                        [&](const QString &k, const QString &v) { sessions.insert(k, v); });
        QTemporaryDir work;
        ChatRequest r;
        r.model = "sub:claude:haiku";
        r.permissionMode = "full";
        r.sessionKey = "real-now";
        r.workingDirectory = work.path();
        r.messages = QJsonArray{QJsonObject{
            {"role", "user"},
            {"content", "Use the Bash tool with run_in_background=true to run exactly: "
                        "sleep 30; echo marker-done . Then write a 600-word essay about rivers."}}};
        ProviderStream *first = p.stream(r, this);
        QSignalSpy firstDone(first, &ProviderStream::finished);
        QTRY_VERIFY_WITH_TIMEOUT(first->keepsBackgroundWork(), 120000);
        QVERIFY(!first->waitingForBackground()); // still writing
        first->yieldTurn();
        QCOMPARE(firstDone.size(), 1);
        QVERIFY(!firstDone.first().at(0).toBool()); // stopped

        // As Skyrix keeps it: what the stopped turn showed, then the new message.
        r.messages.append(QJsonObject{
            {"role", "assistant"},
            {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "Rivers are"}}}}});
        r.messages.append(QJsonObject{
            {"role", "user"}, {"content", "Stop the essay. Reply only with the number 4."}});
        ProviderStream *second = p.stream(r, this);
        bool ended = false;
        QString text;
        connect(second, &ProviderStream::event, this, [&](const AgentEvent &ev) {
            if (ev.type == AgentEvent::Type::TaskFinished && !ev.isError)
                ended = true;
            if (ev.type == AgentEvent::Type::TextDelta)
                text += ev.text;
        });
        QSignalSpy secondDone(second, &ProviderStream::finished);
        QTRY_VERIFY_WITH_TIMEOUT(second->waitingForBackground() || !secondDone.isEmpty(), 120000);
        QVERIFY2(secondDone.isEmpty(), "the background command ended with the stopped turn");
        QVERIFY2(text.contains("4") && !text.contains("Rivers"), qPrintable(text));
        QVERIFY(secondDone.wait(120000));
        QVERIFY(secondDone.first().at(0).toBool());
        QVERIFY(ended);
    }

    // The user writes while a command runs: it goes on in the background, the agent answers at
    // once, and the turn ends only when the command has.
    void realCliMessageIntoARunningCommand()
    {
        if (qEnvironmentVariable("SKYRIX_TEST_REAL_CLI") != QLatin1String("1"))
            QSKIP("set SKYRIX_TEST_REAL_CLI=1 to run it with the real, signed-in claude");
        AccountRef acc;
        acc.id = "real";
        acc.executable = QStandardPaths::findExecutable("claude");
        acc.signedIn = true;
        acc.env = QProcessEnvironment::systemEnvironment();
        Provider p;
        p.setAccountSource([acc] { return acc; });
        QTemporaryDir work;
        ChatRequest r;
        r.model = "sub:claude:haiku";
        r.permissionMode = "full";
        r.sessionKey = "real-steer";
        r.workingDirectory = work.path();
        r.messages = QJsonArray{
            QJsonObject{{"role", "user"},
                        {"content", "Use the Bash tool in the foreground (timeout 100000) to run "
                                    "exactly: sleep 25; echo x > done.txt"}}};
        ProviderStream *s = p.stream(r, this);
        bool running = false, taken = false, doneWhenAnswered = false;
        QString after;
        connect(s, &ProviderStream::event, this, [&](const AgentEvent &ev) {
            if (ev.type == AgentEvent::Type::BlockStop && ev.blockKind == "tool_use")
                running = true;
            if (ev.type == AgentEvent::Type::MessageTaken)
                taken = true;
            if (taken && ev.type == AgentEvent::Type::TextDelta) {
                if (after.isEmpty())
                    doneWhenAnswered = QFile::exists(work.filePath("done.txt"));
                after += ev.text;
            }
        });
        QSignalSpy done(s, &ProviderStream::finished);
        QTRY_VERIFY_WITH_TIMEOUT(running, 60000);
        QTest::qWait(3000);
        QVERIFY(s->steer(QUuid::createUuid().toString(QUuid::WithoutBraces),
                         QJsonArray{QJsonObject{
                             {"type", "text"}, {"text", "Meanwhile: what is 3+4? Digits only."}}}));
        QTRY_VERIFY_WITH_TIMEOUT(after.contains("7"), 20000);
        QVERIFY(!doneWhenAnswered);
        QVERIFY(done.isEmpty());
        QVERIFY(done.wait(90000));
        QVERIFY(done.first().at(0).toBool());
        QVERIFY(QFile::exists(work.filePath("done.txt")));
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

    // Every model call counts, whatever becomes of the turn, and once.
    void countsEveryCall()
    {
        const auto usage = [](int in, int out) {
            return QJsonObject{
                {"input_tokens", in}, {"output_tokens", out}, {"cache_read_input_tokens", 1000}};
        };
        const auto stream = [](const QJsonObject &event, const QJsonValue &parent = {}) {
            return QJsonDocument(QJsonObject{{"type", "stream_event"},
                                             {"session_id", "cli-1"},
                                             {"parent_tool_use_id", parent},
                                             {"event", event}})
                .toJson(QJsonDocument::Compact);
        };
        const auto message = [&](const char *id, int in, int out, const QJsonValue &parent = {},
                                 const char *model = "claude-opus-5-6") {
            return QJsonDocument(QJsonObject{{"type", "assistant"},
                                             {"session_id", "cli-1"},
                                             {"parent_tool_use_id", parent},
                                             {"message", QJsonObject{{"id", id},
                                                                     {"model", model},
                                                                     {"content", QJsonArray()},
                                                                     {"usage", usage(in, out)}}}})
                .toJson(QJsonDocument::Compact);
        };
        LineDecoder d;
        QHash<QString, AgentEvent> calls;
        const auto feed = [&](const QByteArray &line) {
            d.consume(line);
            for (const AgentEvent &e : d.takeCalls()) {
                QCOMPARE(e.type, AgentEvent::Type::CallUsage);
                calls.insert(e.messageId, e);
            }
        };
        feed(stream(
            {{"type", "message_start"},
             {"message",
              QJsonObject{{"id", "m1"}, {"model", "claude-opus-5-6"}, {"usage", usage(10, 1)}}}}));
        QCOMPARE(calls["m1"].usage.outputTokens, 1); // a turn stopped here counts so far
        feed(message("s1", 30, 40, "toolu_1", "claude-haiku-5-5")); // a subagent's, meanwhile
        feed(message("m1", 10, 1)); // a placeholder: changes nothing
        feed(stream({{"type", "message_delta"}, {"usage", usage(10, 500)}}));
        feed(message("x", 0, 0, {}, "<synthetic>"));
        QCOMPARE(calls.size(), 2);
        QCOMPARE(calls["m1"].usage, (Usage{10, 500, 1000, 0}));
        QCOMPARE(calls["m1"].conversation, QString("cli-1"));
        QCOMPARE(calls["s1"].model, QString("claude-haiku-5-5"));
        QCOMPARE(calls["s1"].usage, (Usage{30, 40, 1000, 0}));

        // What a kept process still prints of the turn before is spent as well.
        LineDecoder next;
        next.expectReplay("u-1");
        QVERIFY(next.consume(message("late", 7, 7)).isEmpty());
        QCOMPARE(next.takeCalls().size(), 1);
    }
};

QTEST_GUILESS_MAIN(TestClaudeCli)
#include "test_claude_cli.moc"
