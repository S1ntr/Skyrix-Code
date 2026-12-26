#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <cstdio>
#include <iostream>
#include <string>

#include "core/ToolLabels.h"
#include "providers/codex_cli/CodexProvider.h"

using namespace skyrix;
using namespace skyrix::codexcli;

namespace {

QJsonObject note(const char *method, const QJsonObject &params)
{
    return {{"method", QLatin1String(method)}, {"params", params}};
}

void say(const QJsonObject &o)
{
    const QByteArray line = QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fflush(stdout);
}

// Stands in for `codex app-server` (the test runs itself with "app-server"): the handshake,
// a thread, one turn that streams a message, runs a command after asking for approval,
// reports usage and completes. Lines it got go to SKYRIX_FAKE_LOG.
int fakeAppServer()
{
    QFile log(qEnvironmentVariable("SKYRIX_FAKE_LOG"));
    log.open(QIODevice::WriteOnly);
    std::string raw;
    while (std::getline(std::cin, raw)) {
        const QByteArray line = QByteArray::fromStdString(raw).trimmed();
        log.write(line + '\n');
        log.flush();
        const QJsonObject m = QJsonDocument::fromJson(line).object();
        const QString method = m.value("method").toString();
        const QJsonValue id = m.value("id");
        if (method == QLatin1String("initialize")) {
            say({{"id", id}, {"result", QJsonObject{{"userAgent", "fake"}}}});
        } else if (method == QLatin1String("skills/list")) {
            // One skill of Codex's own, one from Skyrix's root (SKYRIX_FAKE_SKILLS).
            const QString ours = qEnvironmentVariable("SKYRIX_FAKE_SKILLS") + "/review/SKILL.md";
            say({{"id", id},
                 {"result",
                  QJsonObject{
                      {"data", QJsonArray{QJsonObject{
                                   {"cwd", "/p"},
                                   {"skills",
                                    QJsonArray{QJsonObject{{"name", "codex-own"},
                                                           {"path", "C:/codex/skills/own/SKILL.md"},
                                                           {"enabled", true}},
                                               QJsonObject{{"name", "review"},
                                                           {"path", ours},
                                                           {"enabled", true}}}}}}}}}});
        } else if (method == QLatin1String("skills/config/write") ||
                   method == QLatin1String("skills/extraRoots/set")) {
            say({{"id", id}, {"result", QJsonObject()}});
        } else if (method == QLatin1String("thread/start") ||
                   method == QLatin1String("thread/resume")) {
            say({{"id", id}, {"result", QJsonObject{{"thread", QJsonObject{{"id", "th-1"}}}}}});
        } else if (method == QLatin1String("turn/start")) {
            const QJsonObject turn{{"id", "tu-1"}, {"status", "inProgress"}};
            say({{"id", id}, {"result", QJsonObject{{"turn", turn}}}});
            say(note("turn/started", {{"threadId", "th-1"}, {"turn", turn}}));
            say(note("item/reasoning/summaryTextDelta",
                     {{"itemId", "r1"}, {"delta", "Looking at files"}, {"summaryIndex", 0}}));
            say(note("item/started", {{"item", QJsonObject{{"type", "commandExecution"},
                                                           {"id", "c1"},
                                                           {"command", "ls"},
                                                           {"cwd", "/p"},
                                                           {"status", "inProgress"}}}}));
            say({{"id", 900},
                 {"method", "item/commandExecution/requestApproval"},
                 {"params", QJsonObject{{"itemId", "c1"}, {"command", "ls"}, {"reason", "list"}}}});
        } else if (id.toInteger() == 900) { // the user's answer
            const QString decision = m.value("result").toObject().value("decision").toString();
            const bool ok = decision == QLatin1String("accept");
            say(note("item/completed",
                     {{"item", QJsonObject{{"type", "commandExecution"},
                                           {"id", "c1"},
                                           {"command", "ls"},
                                           {"cwd", "/p"},
                                           {"status", ok ? "completed" : "declined"},
                                           {"aggregatedOutput", ok ? "a.txt\n" : ""},
                                           {"exitCode", ok ? QJsonValue(0) : QJsonValue()}}}}));
            say(note("item/agentMessage/delta", {{"itemId", "m1"}, {"delta", "Done: "}}));
            say(note("item/completed", {{"item", QJsonObject{{"type", "agentMessage"},
                                                             {"id", "m1"},
                                                             {"text", "Done: a.txt"}}}}));
            const QJsonObject last{
                {"inputTokens", 1200}, {"cachedInputTokens", 200}, {"outputTokens", 30}};
            say(note(
                "thread/tokenUsage/updated",
                {{"tokenUsage",
                  QJsonObject{{"last", last}, {"total", last}, {"modelContextWindow", 400000}}}}));
            say(note("turn/completed",
                     {{"turn", QJsonObject{{"id", "tu-1"}, {"status", "completed"}}}}));
        }
    }
    return 0;
}

} // namespace

class TestCodex : public QObject {
    Q_OBJECT
private slots:
    void decodesATurn()
    {
        EventDecoder d;
        QList<AgentEvent> all;
        auto feed = [&](const QJsonObject &m) { all += d.consume(m); };
        feed(note("turn/started", {{"turn", QJsonObject{{"id", "t1"}}}}));
        feed(note("item/reasoning/summaryTextDelta", {{"itemId", "r"}, {"delta", "Plan"}}));
        feed(note("item/completed", {{"item", QJsonObject{{"type", "reasoning"},
                                                          {"id", "r"},
                                                          {"summary", QJsonArray{"Plan it"}}}}}));
        feed(note("item/started",
                  {{"item", QJsonObject{{"type", "fileChange"},
                                        {"id", "f"},
                                        {"changes", QJsonArray{QJsonObject{
                                                        {"path", "a.py"},
                                                        {"kind", QJsonObject{{"type", "update"}}},
                                                        {"diff", "@@ -1 +1,2 @@\n-x\n+y\n+z\n"}}}},
                                        {"status", "inProgress"}}}}));
        feed(note("item/completed",
                  {{"item", QJsonObject{{"type", "fileChange"},
                                        {"id", "f"},
                                        {"changes", QJsonArray{QJsonObject{
                                                        {"path", "a.py"},
                                                        {"diff", "@@ -1 +1,2 @@\n-x\n+y\n+z\n"}}}},
                                        {"status", "completed"}}}}));
        feed(note("item/agentMessage/delta", {{"itemId", "m"}, {"delta", "Hel"}}));
        feed(note(
            "item/completed",
            {{"item", QJsonObject{{"type", "agentMessage"}, {"id", "m"}, {"text", "Hello"}}}}));
        feed(
            note("turn/completed", {{"turn", QJsonObject{{"id", "t1"}, {"status", "completed"}}}}));
        QVERIFY(d.finished());
        QVERIFY(!d.failed());
        QCOMPARE(d.turnId(), QString("t1"));

        QStringList text, thinking;
        QString tool;
        for (const AgentEvent &e : all) {
            if (e.type == AgentEvent::Type::TextDelta)
                text << e.text;
            if (e.type == AgentEvent::Type::ThinkingDelta)
                thinking << e.text;
            if (e.type == AgentEvent::Type::BlockStop && e.blockKind == QLatin1String("tool_use"))
                tool = e.toolName;
        }
        QCOMPARE(text.join(""), QString("Hello")); // the rest of the message came at the end
        QCOMPARE(thinking.join(""), QString("Plan it"));
        QCOMPARE(tool, QString("apply_patch"));
        QCOMPARE(all.last().type, AgentEvent::Type::MessageStop);

        const QJsonArray stored = d.assistantContent();
        QCOMPARE(stored.size(), 3);
        QCOMPARE(stored[0].toObject().value("thinking").toString(), QString("Plan it"));
        const QJsonObject t = stored[1].toObject();
        QCOMPARE(t.value("type").toString(), QString("skyrix_tool"));
        QCOMPARE(t.value("input").toObject().value("file_path").toString(), QString("a.py"));
        QCOMPARE(cliEditMeta("apply_patch", t.value("input").toObject()), QString("+2 −1"));
        QCOMPARE(cliToolTarget("apply_patch", t.value("input").toObject()), QString("a.py"));
        QCOMPARE(stored[2].toObject().value("text").toString(), QString("Hello"));
    }

    // A file change started without its diff: when it completes, the call is told again with
    // the diff, so the row shows the lines it changed.
    void fileChangeToldAgainWhenComplete()
    {
        EventDecoder d;
        QList<AgentEvent> all;
        all += d.consume(note("item/started", {{"item", QJsonObject{{"type", "fileChange"},
                                                                    {"id", "f"},
                                                                    {"changes", QJsonArray{}},
                                                                    {"status", "inProgress"}}}}));
        all += d.consume(note(
            "item/completed",
            {{"item", QJsonObject{{"type", "fileChange"},
                                  {"id", "f"},
                                  {"changes",
                                   QJsonArray{QJsonObject{
                                       {"path", "a.py"}, {"diff", "@@ -1 +1,2 @@\n-x\n+y\n+z\n"}}}},
                                  {"status", "completed"}}}}));
        QList<AgentEvent> told;
        for (const AgentEvent &e : all)
            if (e.type == AgentEvent::Type::BlockStop && e.toolId == QLatin1String("f"))
                told << e;
        QCOMPARE(told.size(), 2);
        QCOMPARE(cliEditMeta(told.last().toolName, told.last().input), QString("+2 −1"));
        QCOMPARE(all.last().type, AgentEvent::Type::ToolResult);

        // Unchanged at the end (decodesATurn): told once.
        EventDecoder same;
        const QJsonObject item{{"type", "commandExecution"}, {"id", "c"}, {"command", "ls"}};
        QJsonObject started = item, completed = item;
        started.insert("status", "inProgress");
        completed.insert("status", "completed");
        int stops = 0;
        for (const auto &m : {note("item/started", {{"item", started}}),
                              note("item/completed", {{"item", completed}})})
            for (const AgentEvent &e : same.consume(m))
                stops += e.type == AgentEvent::Type::BlockStop && e.toolId == QLatin1String("c");
        QCOMPARE(stops, 1);
    }

    void commandOutputComesLive()
    {
        EventDecoder d;
        // Output of an item that was never announced is not shown anywhere.
        QVERIFY(d.consume(note("item/commandExecution/outputDelta",
                               {{"itemId", "nope"}, {"delta", "x"}}))
                    .isEmpty());
        d.consume(note("item/started", {{"item", QJsonObject{{"type", "commandExecution"},
                                                             {"id", "c"},
                                                             {"command", "npm i"},
                                                             {"status", "inProgress"}}}}));
        const QList<AgentEvent> out = d.consume(
            note("item/commandExecution/outputDelta", {{"itemId", "c"}, {"delta", " 40%\r"}}));
        QCOMPARE(out.size(), 1);
        QCOMPARE(out.first().type, AgentEvent::Type::ToolOutput);
        QCOMPARE(out.first().toolId, QString("c"));
        QCOMPARE(out.first().text, QString(" 40%\r"));
        QVERIFY(!out.first().replace);
    }

    void failedTurnAndTools()
    {
        EventDecoder d;
        QList<AgentEvent> out;
        out += d.consume(note("item/completed", {{"item", QJsonObject{{"type", "commandExecution"},
                                                                      {"id", "c"},
                                                                      {"command", "make"},
                                                                      {"status", "completed"},
                                                                      {"aggregatedOutput", "boom"},
                                                                      {"exitCode", 2}}}}));
        QCOMPARE(out.last().type, AgentEvent::Type::ToolResult);
        QVERIFY(out.last().isError);
        QVERIFY(out.last().text.contains("exit 2"));
        out = d.consume(note(
            "item/completed",
            {{"item",
              QJsonObject{{"type", "mcpToolCall"},
                          {"id", "x"},
                          {"server", "gh"},
                          {"tool", "issues"},
                          {"arguments", QJsonObject{{"q", 1}}},
                          {"result", QJsonObject{{"content", QJsonArray{QJsonObject{
                                                                 {"type", "text"},
                                                                 {"text", "3 issues"}}}}}}}}}));
        QCOMPARE(out.first().toolName, QString("mcp__gh__issues"));
        QCOMPARE(out.last().text, QString("3 issues"));
        d.consume(
            note("error", {{"error", QJsonObject{{"message", "retrying"}}}, {"willRetry", true}}));
        d.consume(note("error", {{"error", QJsonObject{{"message", "Usage limit reached"}}},
                                 {"willRetry", false}}));
        out =
            d.consume(note("turn/completed",
                           {{"turn", QJsonObject{{"status", "failed"}, {"error", QJsonValue()}}}}));
        QVERIFY(d.failed());
        QCOMPARE(out.last().type, AgentEvent::Type::Error);
        QCOMPARE(out.last().text, QString("Usage limit reached"));
    }

    void modelsAndModes()
    {
        const QJsonArray data =
            QJsonDocument::fromJson(
                "[{\"id\":\"m1\",\"model\":\"gpt-x\",\"displayName\":\"GPT-X\",\"hidden\":false,"
                "\"supportedReasoningEfforts\":[{\"reasoningEffort\":\"low\"},{\"reasoningEffort\":"
                "\"high\"}],"
                "\"inputModalities\":[\"text\",\"image\"]},"
                "{\"id\":\"h\",\"model\":\"hidden\",\"displayName\":\"H\",\"hidden\":true}]")
                .array();
        const QList<ModelInfo> models = Provider::modelsFrom(data);
        QCOMPARE(models.size(), 1);
        QCOMPARE(models[0].id, QString("sub:codex:gpt-x"));
        QCOMPARE(models[0].displayName, QString("GPT-X"));
        QCOMPARE(models[0].effortLevels, QStringList({"low", "high"}));
        QVERIFY(models[0].supportsVision && models[0].visionKnown);
        QCOMPARE(Provider::cliModel("sub:codex:gpt-x"), QString("gpt-x"));

        QCOMPARE(Stream::sandboxFor("plan"), QString("read-only"));
        QCOMPARE(Stream::approvalPolicyFor("plan"), QString("never"));
        QCOMPARE(Stream::sandboxFor("ask"), QString("read-only"));
        QCOMPARE(Stream::approvalPolicyFor("ask"), QString("on-request"));
        QCOMPARE(Stream::sandboxFor("auto"), QString("workspace-write"));
        QCOMPARE(Stream::sandboxFor("full"), QString("danger-full-access"));
        QCOMPARE(Stream::approvalPolicyFor("full"), QString("never"));
    }

    // The whole turn against a stand-in app-server: handshake, a new thread, the turn, an
    // approval answered by the user, the result stored; the next turn resumes the thread.
    void turnAgainstFakeServer()
    {
        QTemporaryDir tmp;
        const QString log = tmp.filePath("server.log");
        AccountRef acc;
        acc.id = "acc1";
        acc.executable = QCoreApplication::applicationFilePath();
        acc.signedIn = true;
        acc.models =
            "[{\"model\":\"gpt-x\",\"displayName\":\"GPT-X\",\"supportedReasoningEfforts\":"
            "[{\"reasoningEffort\":\"low\"},{\"reasoningEffort\":\"high\"}]}]";
        acc.env = QProcessEnvironment::systemEnvironment();
        acc.env.insert("SKYRIX_FAKE_LOG", log);
        acc.env.insert("SKYRIX_FAKE_SKILLS", QDir::cleanPath(tmp.path()));
        QHash<QString, QString> sessions;
        Provider p;
        p.setAccountSource([&] { return acc; });
        p.setSessionMap([&](const QString &k) { return sessions.value(k); },
                        [&](const QString &k, const QString &v) { sessions.insert(k, v); });
        QVERIFY(p.isConfigured());
        p.setSkillsSource([&](const QString &) { return tmp.path(); });
        QCOMPARE(p.models().size(), 1);

        ChatRequest req;
        req.model = "sub:codex:gpt-x";
        req.effort = "medium"; // the model has low and high: the nearest lower one
        req.permissionMode = "ask";
        req.sessionKey = "s1";
        req.workingDirectory = tmp.path();
        req.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "list files"}}};
        ToolSpec lsp;
        lsp.name = "lsp";
        req.hostTools = {lsp}; // Skyrix's own tools: served as the MCP server "skyrix"
        req.runHostTool = [](const QString &, const QJsonObject &, const QString &,
                             skyrix::HostToolReply reply) { reply("ok", false); };
        ProviderStream *s = p.stream(req, this);
        QSignalSpy events(s, &ProviderStream::event);
        QSignalSpy finished(s, &ProviderStream::finished);
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(events.cbegin(), events.cend(),
                                             [](const QList<QVariant> &a) {
                                                 return a.first().value<AgentEvent>().type ==
                                                        AgentEvent::Type::PermissionRequest;
                                             }),
                                 15000);
        AgentEvent ask;
        for (const auto &a : events)
            if (a.first().value<AgentEvent>().type == AgentEvent::Type::PermissionRequest)
                ask = a.first().value<AgentEvent>();
        QCOMPARE(ask.toolName, QString("shell"));
        QCOMPARE(ask.input.value("command").toString(), QString("ls"));
        s->answerPermission(ask.toolId, true, {});
        QVERIFY(finished.wait(15000));
        QVERIFY(finished.first().at(0).toBool());
        const QJsonArray content = finished.first().at(1).toJsonArray();
        QCOMPARE(content.last().toObject().value("text").toString(), QString("Done: a.txt"));
        const QJsonObject tool = content[1].toObject();
        QCOMPARE(tool.value("result").toString(), QString("a.txt"));

        // What the server was told: low effort, Ask's sandbox and policy, a new thread.
        QFile f(log);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray sent = f.readAll();
        QVERIFY2(sent.contains("\"method\":\"thread/start\""), sent.constData());
        QVERIFY(sent.contains("\"sandbox\":\"read-only\""));
        QVERIFY(sent.contains("\"approvalPolicy\":\"on-request\""));
        QVERIFY(sent.contains("\"effort\":\"low\""));
        QVERIFY(sent.contains("\"decision\":\"accept\""));
        QVERIFY2(sent.contains("\"mcp_servers\":{\"skyrix\":{"), sent.constData());
        QVERIFY(sent.contains("http://127.0.0.1:"));
        QVERIFY(sent.contains("\"method\":\"skills/extraRoots/set\""));
        // Codex's own skill is switched off, Skyrix's stays.
        QVERIFY(sent.contains("\"method\":\"skills/config/write\""));
        QVERIFY(sent.contains("codex/skills/own"));
        QVERIFY(!sent.contains("\"path\":\"" + QDir::cleanPath(tmp.path()).toUtf8() + "/review"));
        // Skyrix's tools called over the bridge show as Skyrix's own.
        QCOMPARE(toolLabel("mcp__skyrix__lsp").done, toolLabel("lsp").done);
        QCOMPARE(cliToolTarget("mcp__skyrix__lsp", {{"path", "a.py"}}), QString("a.py"));
        QVERIFY(sessions.value("codex:acc1:s1").startsWith("th-1 "));
        delete s;

        // The next message continues the same thread.
        req.messages.append(QJsonObject{{"role", "assistant"}, {"content", content}});
        req.messages.append(QJsonObject{{"role", "user"}, {"content", "and again"}});
        ProviderStream *s2 = p.stream(req, this);
        QSignalSpy events2(s2, &ProviderStream::event);
        QSignalSpy finished2(s2, &ProviderStream::finished);
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(events2.cbegin(), events2.cend(),
                                             [](const QList<QVariant> &a) {
                                                 return a.first().value<AgentEvent>().type ==
                                                        AgentEvent::Type::PermissionRequest;
                                             }),
                                 15000);
        for (const auto &a : events2)
            if (a.first().value<AgentEvent>().type == AgentEvent::Type::PermissionRequest)
                s2->answerPermission(a.first().value<AgentEvent>().toolId, false, {});
        QVERIFY(finished2.wait(15000));
        QFile f2(log);
        QVERIFY(f2.open(QIODevice::ReadOnly));
        const QByteArray sent2 = f2.readAll();
        QVERIFY2(sent2.contains("\"method\":\"thread/resume\""), sent2.constData());
        QVERIFY(sent2.contains("\"threadId\":\"th-1\""));
        QVERIFY(sent2.contains("\"decision\":\"decline\""));
        delete s2;
        QTest::qWait(500); // the stand-in server exits at the end of its input
    }

    // Codex tells a resumed thread's figures again, and the same ones twice: only new ones
    // count, and they are told while the turn runs.
    void countsOnlyNewTokens()
    {
        const auto told = [](const char *turn, int in, int cached, int out, int lastIn) {
            const auto u = [](int i, int c, int o) {
                return QJsonObject{
                    {"inputTokens", i}, {"cachedInputTokens", c}, {"outputTokens", o}};
            };
            return note("thread/tokenUsage/updated",
                        {{"threadId", "th"},
                         {"turnId", turn},
                         {"tokenUsage",
                          QJsonObject{{"total", u(in, cached, out)}, {"last", u(lastIn, 0, 5)}}}});
        };
        EventDecoder d;
        d.consume(told("t0", 1000, 400, 50, 600)); // the thread as it was
        d.consume(note("turn/started", {{"threadId", "th"}, {"turn", QJsonObject{{"id", "t1"}}}}));
        d.consume(told("t0", 1000, 400, 50, 600));
        QCOMPARE(d.usage(), Usage{});
        const auto first = d.consume(told("t1", 1500, 700, 80, 500));
        QCOMPARE(first.first().type, AgentEvent::Type::UsageUpdate);
        QCOMPARE(first.first().usage, (Usage{200, 30, 300, 0}));
        d.consume(told("t1", 1500, 700, 80, 500));
        QCOMPARE(d.usage(), (Usage{200, 30, 300, 0}));
        d.consume(told("t1", 1600, 700, 90, 100));
        QCOMPARE(d.usage(), (Usage{300, 40, 300, 0}));
    }
};

int main(int argc, char **argv)
{
    if (argc > 1 && QByteArray(argv[1]) == "app-server")
        return fakeAppServer();
    QCoreApplication app(argc, argv);
    TestCodex t;
    return QTest::qExec(&t, argc, argv);
}

#include "test_codex.moc"
