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
#include "providers/acp/AcpProvider.h"

using namespace skyrix;
using namespace skyrix::acp;

namespace {

void say(const QJsonObject &o)
{
    const QByteArray line = QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fflush(stdout);
}

QJsonObject update(const QJsonObject &u)
{
    return {{"method", "session/update"},
            {"params", QJsonObject{{"sessionId", "s1"}, {"update", u}}}};
}

// Stands in for an ACP agent (the test runs itself with "acp-fake"): a session with a model
// selector and a plan mode, a prompt that thinks, asks to run a command, edits a file and
// answers. Lines it got go to SKYRIX_FAKE_LOG.
int fakeAgent()
{
    QFile log(qEnvironmentVariable("SKYRIX_FAKE_LOG"));
    log.open(QIODevice::WriteOnly);
    std::string raw;
    QJsonValue promptId;
    while (std::getline(std::cin, raw)) {
        const QByteArray line = QByteArray::fromStdString(raw).trimmed();
        log.write(line + '\n');
        log.flush();
        const QJsonObject m = QJsonDocument::fromJson(line).object();
        const QString method = m.value("method").toString();
        const QJsonValue id = m.value("id");
        const QJsonObject models{
            {"id", "model"},
            {"category", "model"},
            {"type", "select"},
            {"currentValue", "fast"},
            {"options", QJsonArray{QJsonObject{{"value", "fast"}, {"name", "Fast"}},
                                   QJsonObject{{"value", "smart"}, {"name", "Smart"}}}}};
        if (method == QLatin1String("initialize")) {
            say({{"id", id},
                 {"result",
                  QJsonObject{{"protocolVersion", 1},
                              {"agentCapabilities",
                               QJsonObject{{"loadSession", true},
                                           {"mcpCapabilities", QJsonObject{{"http", true}}}}}}}});
        } else if (method == QLatin1String("session/new") &&
                   qEnvironmentVariableIsSet("SKYRIX_FAKE_AUTH")) {
            say({{"id", id},
                 {"error", QJsonObject{{"code", -32000}, {"message", "Authentication required"}}}});
        } else if (method == QLatin1String("session/new")) {
            const QJsonObject thinking{{"id", "thought_level"},
                                       {"category", "thought_level"},
                                       {"type", "select"},
                                       {"currentValue", "high"},
                                       {"options", QJsonArray{QJsonObject{{"value", "low"}},
                                                              QJsonObject{{"value", "high"}},
                                                              QJsonObject{{"value", "xhigh"}}}}};
            say({{"id", id},
                 {"result",
                  QJsonObject{
                      {"sessionId", "s1"},
                      {"_meta",
                       QJsonObject{{"antigravity",
                                    QJsonObject{{"tier", QJsonObject{{"id", "free-tier"},
                                                                     {"name", "Starter"}}}}}}},
                      {"configOptions", QJsonArray{models, thinking}},
                      {"modes", QJsonObject{{"currentModeId", "build"},
                                            {"availableModes",
                                             QJsonArray{QJsonObject{{"id", "build"}},
                                                        QJsonObject{{"id", "plan"}}}}}}}}});
            // OpenCode: the cached list first, the current one a moment later.
            if (qEnvironmentVariableIsSet("SKYRIX_FAKE_CORRECT")) {
                QJsonObject current = models;
                current.insert("options", QJsonArray{QJsonObject{{"value", "fast"}},
                                                     QJsonObject{{"value", "new"}},
                                                     QJsonObject{{"value", "newer"}}});
                say(update({{"sessionUpdate", "config_option_update"},
                            {"configOptions", QJsonArray{current}}}));
            }
            if (qEnvironmentVariableIsSet("SKYRIX_FAKE_USAGE"))
                say(update({{"sessionUpdate", "available_commands_update"},
                            {"availableCommands", QJsonArray{QJsonObject{{"name", "usage"}}}}}));
        } else if (method == QLatin1String("session/prompt") &&
                   line.contains("\"text\":\"/usage\"")) {
            say(update({{"sessionUpdate", "agent_message_chunk"},
                        {"content",
                         QJsonObject{{"type", "text"},
                                     {"text", "### Quota\n- **Gemini Models**\n  - Weekly Limit "
                                              "Remaining: 97% (resets 2026-12-27 10:46 CET)"}}}}));
            say({{"id", id}, {"result", QJsonObject{{"stopReason", "end_turn"}}}});
        } else if (method == QLatin1String("session/load")) {
            say(update({{"sessionUpdate", "agent_message_chunk"},
                        {"content", QJsonObject{{"type", "text"}, {"text", "OLD HISTORY"}}}}));
            say({{"id", id}, {"result", QJsonObject{{"configOptions", QJsonArray{models}}}}});
        } else if (method == QLatin1String("session/set_config_option") ||
                   method == QLatin1String("session/set_mode")) {
            say({{"id", id}, {"result", QJsonObject()}});
        } else if (method == QLatin1String("session/prompt")) {
            promptId = id;
            say(update({{"sessionUpdate", "agent_thought_chunk"},
                        {"content", QJsonObject{{"type", "text"}, {"text", "Thinking"}}}}));
            say(update({{"sessionUpdate", "tool_call"},
                        {"toolCallId", "t1"},
                        {"title", "Run tests"},
                        {"kind", "execute"},
                        {"status", "pending"},
                        {"rawInput", QJsonObject{{"command", "make test"}}}}));
            say({{"id", 77},
                 {"method", "session/request_permission"},
                 {"params",
                  QJsonObject{{"sessionId", "s1"},
                              {"toolCall", QJsonObject{{"toolCallId", "t1"}}},
                              {"options", QJsonArray{QJsonObject{{"optionId", "yes"},
                                                                 {"name", "Allow"},
                                                                 {"kind", "allow_once"}},
                                                     QJsonObject{{"optionId", "no"},
                                                                 {"name", "Reject"},
                                                                 {"kind", "reject_once"}}}}}}});
        } else if (id.toInteger() == 77) {
            const bool ok = m.value("result")
                                .toObject()
                                .value("outcome")
                                .toObject()
                                .value("optionId")
                                .toString() == QLatin1String("yes");
            say(update({{"sessionUpdate", "tool_call_update"},
                        {"toolCallId", "t1"},
                        {"status", ok ? "completed" : "failed"},
                        {"content",
                         QJsonArray{QJsonObject{
                             {"type", "content"},
                             {"content", QJsonObject{{"type", "text"},
                                                     {"text", ok ? "2 passed" : "denied"}}}}}}}));
            say(update(
                {{"sessionUpdate", "tool_call"},
                 {"toolCallId", "t2"},
                 {"title", "Edit a.py"},
                 {"kind", "edit"},
                 {"status", "completed"},
                 {"content", QJsonArray{QJsonObject{
                                 {"type", "diff"},
                                 {"path", qEnvironmentVariable("SKYRIX_FAKE_ROOT") + "/a.py"},
                                 {"oldText", "x = 1\n"},
                                 {"newText", "x = 2\ny = 3\n"}}}}}));
            say(update({{"sessionUpdate", "agent_message_chunk"},
                        {"content", QJsonObject{{"type", "text"}, {"text", "All "}}}}));
            say(update({{"sessionUpdate", "agent_message_chunk"},
                        {"content", QJsonObject{{"type", "text"}, {"text", "done."}}}}));
            say(update({{"sessionUpdate", "usage_update"}, {"used", 5000}, {"size", 200000}}));
            say({{"id", promptId}, {"result", QJsonObject{{"stopReason", "end_turn"}}}});
        }
    }
    return 0;
}

AgentSpec fakeSpec()
{
    AgentSpec s = AgentSpec::opencode();
    s.args = {"acp-fake"};
    return s;
}

} // namespace

class TestAcp : public QObject {
    Q_OBJECT
private slots:
    void decides()
    {
        QCOMPARE(decide("ask", "read"), QString("allow"));
        QCOMPARE(decide("ask", "edit"), QString("ask"));
        QCOMPARE(decide("ask", "execute"), QString("ask"));
        QCOMPARE(decide("auto", "edit"), QString("allow"));
        QCOMPARE(decide("auto", "execute"), QString("ask"));
        QCOMPARE(decide("plan", "edit"), QString("reject"));
        QCOMPARE(decide("plan", "search"), QString("allow"));
        QCOMPARE(decide("full", "execute"), QString("allow"));
    }

    void models()
    {
        const QJsonArray config =
            QJsonDocument::fromJson(
                "[{\"id\":\"mode\",\"category\":\"mode\",\"options\":[]},"
                "{\"id\":\"model\",\"category\":\"model\",\"type\":\"select\",\"options\":["
                "{\"group\":\"g\",\"name\":\"G\",\"options\":[{\"value\":\"opencode/"
                "a\",\"name\":\"A\"}]},"
                "{\"value\":\"venice/b\",\"name\":\"venice/B\"}]}]")
                .array();
        const QJsonArray options = modelOptions(config);
        QCOMPARE(options.size(), 2);
        const QList<ModelInfo> m = modelsFrom(options, AgentSpec::opencode());
        QCOMPARE(m[0].id, QString("sub:opencode:opencode/a"));
        QCOMPARE(m[1].displayName, QString("venice/B"));
        // OpenCode's own plans say which one a model comes with.
        const QList<ModelInfo> plan = modelsFrom(
            QJsonDocument::fromJson(
                "[{\"value\":\"opencode-go/kimi\",\"name\":\"opencode-go/Kimi\"},"
                "{\"value\":\"opencode/pickle-free\",\"name\":\"opencode/Pickle Free\"}]")
                .array(),
            AgentSpec::opencode());
        QCOMPARE(plan[0].displayName, QString("Kimi"));
        QCOMPARE(plan[0].note, QString("Go"));
        QCOMPARE(plan[1].displayName, QString("Pickle"));
        QCOMPARE(plan[1].note, QString("Free"));
        // No account (OpenCode's free plan): only free models are listed, whatever their name.
        const QList<ModelInfo> anon = modelsFrom(
            QJsonDocument::fromJson("[{\"value\":\"opencode/big-pickle\",\"name\":\"opencode/Big "
                                    "Pickle\"}]")
                .array(),
            AgentSpec::opencode(), QStringLiteral("free"));
        QCOMPARE(anon[0].displayName, QString("Big Pickle"));
        QCOMPARE(anon[0].note, QString("Free"));
        QCOMPARE(m[1].provider, QString("opencode-subscription"));
    }

    // Antigravity: the account's folder by option, the plan from the session's _meta, the
    // thinking levels with every model.
    void antigravity()
    {
        const AgentSpec a = AgentSpec::antigravity();
        QCOMPARE(a.providerId, QString("antigravity-subscription"));
        const QStringList args = a.argsFor("C:/acc");
        QCOMPARE(args.first(), QString("acp"));
        QCOMPARE(QDir::fromNativeSeparators(args.last()), QString("C:/acc/.gemini"));
        QCOMPARE(args.at(1), QString("--gemini-dir"));
        QCOMPARE(AgentSpec::opencode().argsFor("C:/acc"), QStringList{"acp"});

        const auto tier = [](const char *id, const char *name) {
            return QJsonObject{
                {"_meta",
                 QJsonObject{{"antigravity",
                              QJsonObject{{"tier", QJsonObject{{"id", id}, {"name", name}}}}}}}};
        };
        QCOMPARE(planFrom(tier("free-tier", "Antigravity Starter Quota")), QString("free"));
        QCOMPARE(planFrom(tier("g1-pro-tier", "Google AI Pro")), QString("Google AI Pro"));
        QCOMPARE(planFrom({}), QString());

        const QJsonArray options = modelOptions(
            QJsonDocument::fromJson(
                "[{\"id\":\"model\",\"category\":\"model\",\"options\":[{\"value\":\"g4\","
                "\"name\":\"Gemini 4\"}]},{\"id\":\"thought_level\",\"category\":"
                "\"thought_level\",\"options\":[{\"value\":\"low\"},{\"value\":\"high\"}]}]")
                .array());
        const QList<ModelInfo> m = modelsFrom(options, a);
        QCOMPARE(m.size(), 1);
        QCOMPARE(m[0].id, QString("sub:antigravity:g4"));
        QVERIFY(m[0].supportsEffort);
        QCOMPARE(m[0].effortLevels, (QStringList{"low", "high"}));
    }

    // The probe: models with their thinking levels and the plan; a session refused for want
    // of a sign-in says so.
    void infoRequestPlanAndSignIn()
    {
        QTemporaryDir tmp;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("SKYRIX_FAKE_LOG", tmp.filePath("info.log"));
        InfoRequest r(fakeSpec(), QCoreApplication::applicationFilePath(), env, tmp.path());
        QSignalSpy done(&r, &InfoRequest::finished);
        r.start();
        QVERIFY(done.wait(15000));
        QVERIFY(done.first().at(0).toBool());
        const QJsonArray models = done.first().at(1).toJsonArray();
        QCOMPARE(models.size(), 2);
        QCOMPARE(models[0].toObject().value("efforts").toArray().size(), 3);
        QCOMPARE(r.plan(), QString("free"));
        QVERIFY(!r.authRequired());

        env.insert("SKYRIX_FAKE_AUTH", "1");
        InfoRequest out(fakeSpec(), QCoreApplication::applicationFilePath(), env, tmp.path());
        QSignalSpy done2(&out, &InfoRequest::finished);
        out.start();
        QVERIFY(done2.wait(15000));
        QVERIFY(!done2.first().at(0).toBool());
        QVERIFY(out.authRequired());
    }

    // A list the agent corrects right after opening the session: the corrected one counts.
    void infoRequestTakesCorrectedList()
    {
        QTemporaryDir tmp;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("SKYRIX_FAKE_LOG", tmp.filePath("info.log"));
        env.insert("SKYRIX_FAKE_CORRECT", "1");
        InfoRequest r(fakeSpec(), QCoreApplication::applicationFilePath(), env, tmp.path());
        QSignalSpy done(&r, &InfoRequest::finished);
        r.start();
        QVERIFY(done.wait(15000));
        QVERIFY(done.first().at(0).toBool());
        const QJsonArray models = done.first().at(1).toJsonArray();
        QCOMPARE(models.size(), 3);
        QCOMPARE(models[2].toObject().value("value").toString(), QString("newer"));
    }

    // The effort picked: the nearest thinking level the model has, set before the prompt.
    void effortSetsThinkingLevel()
    {
        QTemporaryDir tmp;
        const QString log = tmp.filePath("agent.log");
        AccountRef acc;
        acc.id = "a1";
        acc.executable = QCoreApplication::applicationFilePath();
        acc.signedIn = true;
        acc.models = "[{\"value\":\"fast\",\"name\":\"Fast\",\"efforts\":[\"low\",\"high\","
                     "\"xhigh\"]}]";
        acc.env = QProcessEnvironment::systemEnvironment();
        acc.env.insert("SKYRIX_FAKE_LOG", log);
        Provider p(fakeSpec());
        p.setAccountSource([&] { return acc; });
        ChatRequest req;
        req.model = "sub:opencode:fast";
        req.effort = "max"; // the model goes up to xhigh
        req.permissionMode = "full";
        req.sessionKey = "e";
        req.workingDirectory = QDir::cleanPath(tmp.path());
        req.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "hi"}}};
        ProviderStream *s = p.stream(req, this);
        QSignalSpy finished(s, &ProviderStream::finished);
        QVERIFY(finished.wait(15000));
        QFile f(log);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray sent = f.readAll();
        QVERIFY2(sent.contains("\"configId\":\"thought_level\""), sent.constData());
        QVERIFY(sent.contains("\"value\":\"xhigh\""));
        delete s;
        QTest::qWait(300);
    }

    void runningCallReportsItsOutput()
    {
        Decoder d("C:/proj");
        d.consume({{"sessionUpdate", "tool_call"},
                   {"toolCallId", "x"},
                   {"title", "npm test"},
                   {"kind", "execute"},
                   {"status", "in_progress"}});
        const auto progress = [&](const char *text) {
            return d.consume(
                {{"sessionUpdate", "tool_call_update"},
                 {"toolCallId", "x"},
                 {"content", QJsonArray{QJsonObject{
                                 {"type", "content"},
                                 {"content", QJsonObject{{"type", "text"}, {"text", text}}}}}}});
        };
        QList<AgentEvent> out = progress("1 passing");
        QCOMPARE(out.size(), 1);
        QCOMPARE(out.first().type, AgentEvent::Type::ToolOutput);
        QVERIFY(out.first().replace); // each update carries all of it
        QCOMPARE(out.first().text, QString("1 passing"));
        QVERIFY(progress("1 passing").isEmpty()); // nothing new
        out = d.consume(
            {{"sessionUpdate", "tool_call_update"}, {"toolCallId", "x"}, {"status", "completed"}});
        QCOMPARE(out.last().type, AgentEvent::Type::ToolResult);
        QCOMPARE(out.last().text, QString("1 passing"));
    }

    // OpenCode announces an edit before its input is known ({title: "edit", rawInput: {}}),
    // then sends the input, then the diff: the call is told again each time it changes, so
    // the row shows the file and the lines, not "edit" and "+0 −0".
    void editAnnouncedBeforeItsInput()
    {
        Decoder d("C:/proj");
        QList<AgentEvent> out = d.consume({{"sessionUpdate", "tool_call"},
                                           {"toolCallId", "e"},
                                           {"title", "edit"},
                                           {"kind", "edit"},
                                           {"status", "pending"},
                                           {"locations", QJsonArray{}},
                                           {"rawInput", QJsonObject{}}});
        QCOMPARE(out.last().type, AgentEvent::Type::BlockStop);
        QCOMPARE(cliEditMeta(out.last().toolName, out.last().input), QString("+0 −0"));

        const QJsonObject raw{{"filePath", "C:/proj/src/a.py"},
                              {"oldString", "a = 1\n"},
                              {"newString", "a = 2\nb = 3\n"}};
        out = d.consume({{"sessionUpdate", "tool_call_update"},
                         {"toolCallId", "e"},
                         {"status", "in_progress"},
                         {"title", "src/a.py"},
                         {"locations", QJsonArray{QJsonObject{{"path", "C:/proj/src/a.py"}}}},
                         {"rawInput", raw}});
        QCOMPARE(out.size(), 1);
        QCOMPARE(out.first().type, AgentEvent::Type::BlockStop);
        QCOMPARE(out.first().toolId, QString("e"));
        QCOMPARE(out.first().input.value("file_path").toString(), QString("src/a.py"));
        QCOMPARE(cliEditMeta(out.first().toolName, out.first().input), QString("+2 −1"));
        QVERIFY(!out.first().input.value("patch").toArray().isEmpty());

        // The same input again: nothing to tell.
        QVERIFY(
            d.consume(
                 {{"sessionUpdate", "tool_call_update"}, {"toolCallId", "e"}, {"rawInput", raw}})
                .isEmpty());

        // Done, with the diff: the same lines, one result.
        out = d.consume({{"sessionUpdate", "tool_call_update"},
                         {"toolCallId", "e"},
                         {"status", "completed"},
                         {"content", QJsonArray{QJsonObject{{"type", "diff"},
                                                            {"path", "C:/proj/src/a.py"},
                                                            {"oldText", "a = 1\n"},
                                                            {"newText", "a = 2\nb = 3\n"}}}}});
        QCOMPARE(out.last().type, AgentEvent::Type::ToolResult);
        const QJsonObject stored =
            d.assistantContent().first().toObject().value("input").toObject();
        QCOMPARE(stored.value("file_path").toString(), QString("src/a.py"));
        QCOMPARE(cliEditMeta("apply_patch", stored), QString("+2 −1"));
    }

    // Antigravity reports an MCP tool as a command titled "MCP Tool <name>": shown as that tool.
    void mcpToolTitledAsCommand()
    {
        Decoder d("C:/proj");
        d.consume({{"sessionUpdate", "tool_call"},
                   {"toolCallId", "m"},
                   {"title", "MCP Tool browser_click"},
                   {"kind", "execute"},
                   {"status", "pending"},
                   {"rawInput", QJsonObject{{"ref", 15}}}});
        const Decoder::Tool t = d.knownTool("m");
        QCOMPARE(t.name, QString("browser_click"));
        QCOMPARE(t.input.value("ref").toInt(), 15);
    }

    // Newer Antigravity wraps the call: {"ServerName", "ToolName", "Arguments"}.
    void mcpToolWrapped()
    {
        Decoder d("C:/proj");
        d.consume({{"sessionUpdate", "tool_call"},
                   {"toolCallId", "w"},
                   {"title", "MCP Tool browser_click"},
                   {"kind", "execute"},
                   {"status", "pending"},
                   {"rawInput", QJsonObject{{"Arguments", QJsonObject{{"ref", 35}}},
                                            {"ServerName", "skyrix"},
                                            {"ToolName", "browser_click"}}}});
        const Decoder::Tool t = d.knownTool("w");
        QCOMPARE(t.name, QString("mcp__skyrix__browser_click"));
        QCOMPARE(t.input, QJsonObject({{"ref", 35}}));
    }

    void decodes()
    {
        Decoder d("C:/proj");
        QList<AgentEvent> all;
        all += d.consume({{"sessionUpdate", "agent_message_chunk"},
                          {"content", QJsonObject{{"type", "text"}, {"text", "Hi"}}}});
        all += d.consume({{"sessionUpdate", "tool_call"},
                          {"toolCallId", "r"},
                          {"title", "Read file"},
                          {"kind", "read"},
                          {"locations", QJsonArray{QJsonObject{{"path", "C:/proj/src/a.py"}}}}});
        all += d.consume({{"sessionUpdate", "tool_call_update"},
                          {"toolCallId", "r"},
                          {"status", "completed"},
                          {"rawOutput", QJsonObject{{"output", "content"}}}});
        all += d.consume({{"sessionUpdate", "tool_call_update"},
                          {"toolCallId", "r"},
                          {"status", "completed"}}); // again
        all += d.consume({{"sessionUpdate", "agent_message_chunk"},
                          {"content", QJsonObject{{"type", "text"}, {"text", "Bye"}}}});
        all += d.finish("end_turn");
        int results = 0;
        for (const AgentEvent &e : all)
            if (e.type == AgentEvent::Type::ToolResult)
                ++results;
        QCOMPARE(results, 1); // a repeated update is not a second result
        const QJsonArray c = d.assistantContent();
        QCOMPARE(c.size(), 3); // text, tool, text: the tool splits the message
        QCOMPARE(c[1].toObject().value("input").toObject().value("file_path").toString(),
                 QString("src/a.py"));
        QCOMPARE(c[1].toObject().value("result").toString(), QString("content"));
        QCOMPARE(all.last().type, AgentEvent::Type::MessageStop);

        Decoder stopped;
        stopped.finish("cancelled");
        QVERIFY(stopped.failed());
    }

    // A whole prompt against a stand-in agent: the model switched, a command asked about,
    // an edit allowed by the mode, the answer stored; the next prompt loads the same session
    // and its replayed history does not show.
    void promptAgainstFakeAgent()
    {
        QTemporaryDir tmp;
        const QString log = tmp.filePath("agent.log");
        AccountRef acc;
        acc.id = "o1";
        acc.executable = QCoreApplication::applicationFilePath();
        acc.signedIn = true;
        acc.models =
            "[{\"value\":\"fast\",\"name\":\"Fast\"},{\"value\":\"smart\",\"name\":\"Smart\"}]";
        acc.env = QProcessEnvironment::systemEnvironment();
        acc.env.insert("SKYRIX_FAKE_LOG", log);
        acc.env.insert("SKYRIX_FAKE_ROOT", QDir::cleanPath(tmp.path()));
        QHash<QString, QString> sessions;
        Provider p(fakeSpec());
        p.setAccountSource([&] { return acc; });
        p.setSessionMap([&](const QString &k) { return sessions.value(k); },
                        [&](const QString &k, const QString &v) { sessions.insert(k, v); });
        QCOMPARE(p.models().size(), 2);

        ChatRequest req;
        req.model = "sub:opencode:smart";
        req.permissionMode = "auto"; // edits go, commands ask
        req.sessionKey = "k";
        req.workingDirectory = QDir::cleanPath(tmp.path());
        req.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "run the tests"}}};
        ToolSpec lsp;
        lsp.name = "lsp";
        req.hostTools = {lsp}; // Skyrix's own tools: the MCP server "skyrix" over HTTP
        req.runHostTool = [](const QString &, const QJsonObject &, const QString &,
                             skyrix::HostToolReply reply) { reply("ok", false); };
        ProviderStream *s = p.stream(req, this);
        QSignalSpy events(s, &ProviderStream::event);
        QSignalSpy finished(s, &ProviderStream::finished);
        auto asked = [&events] {
            for (const auto &a : events)
                if (a.first().value<AgentEvent>().type == AgentEvent::Type::PermissionRequest)
                    return a.first().value<AgentEvent>();
            return AgentEvent();
        };
        QTRY_VERIFY_WITH_TIMEOUT(!asked().toolId.isEmpty(), 15000);
        QCOMPARE(asked().toolName, QString("shell"));
        QCOMPARE(asked().input.value("command").toString(), QString("make test"));
        s->answerPermission(asked().toolId, true, {});
        QVERIFY(finished.wait(15000));
        QVERIFY(finished.first().at(0).toBool());
        const QJsonArray content = finished.first().at(1).toJsonArray();
        QCOMPARE(content.last().toObject().value("text").toString(), QString("All done."));
        QJsonObject edit;
        for (const auto &v : content)
            if (v.toObject().value("name").toString() == QLatin1String("apply_patch"))
                edit = v.toObject();
        QCOMPARE(edit.value("input").toObject().value("file_path").toString(), QString("a.py"));
        QCOMPARE(cliEditMeta("apply_patch", edit.value("input").toObject()), QString("+2 −1"));
        bool context = false;
        for (const auto &a : events)
            if (a.first().value<AgentEvent>().type == AgentEvent::Type::ContextUpdate)
                context = a.first().value<AgentEvent>().contextWindow == 200000;
        QVERIFY(context);

        QFile f(log);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray sent = f.readAll();
        QVERIFY2(sent.contains("\"method\":\"session/set_config_option\""), sent.constData());
        QVERIFY(sent.contains("\"value\":\"smart\""));
        QVERIFY2(sent.contains("\"type\":\"http\""), sent.constData());
        QVERIFY(sent.contains("http://127.0.0.1:"));
        QVERIFY(sent.contains("\"optionId\":\"yes\""));
        QVERIFY(sessions.value("opencode:o1:k").startsWith("s1 "));
        delete s;
        QTest::qWait(300);

        // Next message: the session is loaded (its replay is not this turn); plan mode
        // switches the agent's own plan mode and rejects the command by itself.
        req.messages.append(QJsonObject{{"role", "assistant"}, {"content", content}});
        req.messages.append(QJsonObject{{"role", "user"}, {"content", "again"}});
        req.permissionMode = "plan";
        req.model = "sub:opencode:fast";
        ProviderStream *s2 = p.stream(req, this);
        QSignalSpy events2(s2, &ProviderStream::event);
        QSignalSpy finished2(s2, &ProviderStream::finished);
        QVERIFY(finished2.wait(15000));
        for (const auto &a : events2) {
            const AgentEvent e = a.first().value<AgentEvent>();
            QVERIFY(e.type != AgentEvent::Type::PermissionRequest);
            QVERIFY(!e.text.contains("OLD HISTORY"));
        }
        QFile f2(log);
        QVERIFY(f2.open(QIODevice::ReadOnly));
        const QByteArray sent2 = f2.readAll();
        QVERIFY2(sent2.contains("\"method\":\"session/load\""), sent2.constData());
        QVERIFY(sent2.contains("\"optionId\":\"no\""));
        QVERIFY(sent2.contains("Plan mode"));
        delete s2;
        QTest::qWait(500);
    }

    void tokensOfAPrompt()
    {
        QCOMPARE(usageFrom({{"usage", QJsonObject{{"inputTokens", 100},
                                                  {"outputTokens", 20},
                                                  {"cachedReadTokens", 50},
                                                  {"thoughtTokens", 5},
                                                  {"totalTokens", 175}}}}),
                 (Usage{100, 25, 50, 0}));
        // Totals that hold the cached part and the thinking already.
        QCOMPARE(usageFrom({{"usage", QJsonObject{{"inputTokens", 150},
                                                  {"outputTokens", 25},
                                                  {"cachedReadTokens", 50},
                                                  {"thoughtTokens", 5},
                                                  {"totalTokens", 175}}}}),
                 (Usage{100, 25, 50, 0}));
        const QJsonObject quota{
            {"token_count", QJsonObject{{"input_tokens", 7}, {"output_tokens", 3}}}};
        QCOMPARE(usageFrom({{"_meta", QJsonObject{{"quota", quota}}}}), (Usage{7, 3, 0, 0}));
        QCOMPARE(usageFrom({{"stopReason", "end_turn"}}), Usage{});
    }

    void limitsFromText()
    {
        const PlanLimits l = limitsFromUsageText(
            "### Session\n- Context: 5%\n\n### Quota\n- **Claude Models**\n"
            "  - Weekly Limit Remaining: 10% (resets 2026-12-28 09:00 CET)\n"
            "- **Gemini Models**\n"
            "  - Weekly Limit Remaining: 97% (resets 2026-12-27 10:46 CET)\n"
            "  - Five-Hour Limit Remaining: 60.5% (resets 2026-12-26 12:00 UTC)\n");
        QVERIFY(qAbs(l.weekly - 0.03) < 1e-9);
        QVERIFY(qAbs(l.fiveHour - 0.395) < 1e-9);
        QCOMPARE(l.weeklyResets, QDateTime(QDate(2026, 12, 27), QTime(10, 46)));
        QCOMPARE(l.fiveHourResets.toUTC().time(), QTime(12, 0));
        QVERIFY(!limitsFromUsageText("Nothing to say about 50%").known());
    }

    // Antigravity tells its limits when asked by its own command; no other agent is asked.
    void infoRequestAsksForLimits()
    {
        QTemporaryDir tmp;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("SKYRIX_FAKE_LOG", tmp.filePath("info.log"));
        env.insert("SKYRIX_FAKE_USAGE", "1");
        for (const bool antigravity : {true, false}) {
            AgentSpec spec = antigravity ? AgentSpec::antigravity() : AgentSpec::opencode();
            spec.args = {"acp-fake"};
            InfoRequest r(spec, QCoreApplication::applicationFilePath(), env, tmp.path());
            QSignalSpy done(&r, &InfoRequest::finished);
            r.start();
            QVERIFY(done.wait(15000));
            QVERIFY(done.first().at(0).toBool());
            QCOMPARE(r.limits().known(), antigravity);
            QCOMPARE(r.limits().fiveHour, -1.0);
        }
    }

    // Dev: the limits of the real, signed-in Antigravity (no model is asked).
    void realAntigravityLimits()
    {
        const QString exe = qEnvironmentVariable("SKYRIX_TEST_REAL_AGY");
        if (exe.isEmpty())
            QSKIP("set SKYRIX_TEST_REAL_AGY=<path of agy> to run it");
        AgentSpec spec = AgentSpec::antigravity();
        spec.args = spec.argsFor(qEnvironmentVariable("SKYRIX_TEST_REAL_AGY_HOME"));
        QTemporaryDir tmp;
        InfoRequest r(spec, exe, QProcessEnvironment::systemEnvironment(), tmp.path());
        QSignalSpy done(&r, &InfoRequest::finished);
        r.start();
        QVERIFY(done.wait(60000));
        qInfo() << r.plan() << r.sessionId() << "weekly" << r.limits().weekly
                << r.limits().weeklyResets << "five hours" << r.limits().fiveHour;
        QVERIFY(r.limits().known());
    }
};

int main(int argc, char **argv)
{
    if (argc > 1 && QByteArray(argv[1]) == "acp-fake")
        return fakeAgent();
    QCoreApplication app(argc, argv);
    TestAcp t;
    return QTest::qExec(&t, argc, argv);
}

#include "test_acp.moc"
