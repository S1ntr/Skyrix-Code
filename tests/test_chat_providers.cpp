#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QtTest>

#include "FakeHttpServer.h"
#include "app/SessionManager.h"
#include "providers/ProviderCatalog.h"
#include "providers/SseParser.h"
#include "providers/google/Gemini.h"
#include "providers/openai/ChatCompletions.h"

using namespace skyrix;
using Type = AgentEvent::Type;

// OpenAI-compatible Chat Completions and Gemini: request bodies, stream decoding,
// transport (paths, auth headers) and history portability between providers.
class TestChatProviders : public QObject {
    Q_OBJECT

    static QByteArray fixture(const char *name)
    {
        QFile f(QFINDTESTDATA(QStringLiteral("fixtures/") + QLatin1String(name)));
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    }
    static QList<AgentEvent> decode(StreamDecoder &d, const QByteArray &bytes)
    {
        SseParser p;
        QList<AgentEvent> out;
        for (const SseEvent &e : p.feed(bytes))
            out += d.consume(e);
        for (const SseEvent &e : p.finish())
            out += d.consume(e);
        out += d.streamEnded();
        return out;
    }
    static QString joined(const QList<AgentEvent> &ev, Type t)
    {
        QString s;
        for (const AgentEvent &e : ev)
            if (e.type == t)
                s += e.text;
        return s;
    }
    static ChatRequest request(const QString &model)
    {
        ChatRequest r;
        r.model = model;
        r.system = "Be brief.";
        r.messages = QJsonArray{
            QJsonObject{{"role", "user"},
                        {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "hi"}}}}},
            QJsonObject{{"role", "assistant"},
                        {"content", QJsonArray{QJsonObject{{"type", "thinking"}, {"thinking", "t"}},
                                               QJsonObject{{"type", "text"},
                                                           {"text", "hello"},
                                                           {"thoughtSignature", "GSIG"}}}}},
            QJsonObject{{"role", "user"}, {"content", "again"}}};
        return r;
    }
    struct Run {
        QList<AgentEvent> events;
        bool ok = false, done = false;
        QJsonArray content;
        QString stop;
    };
    static Run run(ProviderStream *s)
    {
        Run r;
        QObject::connect(s, &ProviderStream::event, [&r](const AgentEvent &e) { r.events << e; });
        QObject::connect(s, &ProviderStream::finished,
                         [&r](bool ok, const QJsonArray &c, const QString &stop) {
                             r.ok = ok;
                             r.content = c;
                             r.stop = stop;
                             r.done = true;
                         });
        QTest::qWaitFor([&r] { return r.done; }, 5000);
        return r;
    }

private slots:
    void compatBody()
    {
        const QJsonObject b =
            openai::buildBody(request("gpt-x"), openai::compatOptionsFor("openai"));
        QCOMPARE(b["stream"].toBool(), true);
        QVERIFY(b["stream_options"].toObject()["include_usage"].toBool());
        const QJsonArray m = b["messages"].toArray();
        QCOMPARE(m.size(), 4);
        QCOMPARE(m[0].toObject()["role"].toString(), QStringLiteral("system"));
        QCOMPARE(m[2].toObject()["content"].toString(),
                 QStringLiteral("hello")); // thinking dropped
        QCOMPARE(m[3].toObject()["content"].toString(), QStringLiteral("again"));
        QVERIFY(!b.contains("reasoning"));

        QVERIFY(!openai::buildBody(request("m"), openai::compatOptionsFor("mistral"))
                     .contains("stream_options"));
        QCOMPARE(
            openai::buildBody(request("m"), openai::compatOptionsFor("openrouter"))["reasoning"]
                .toObject()["effort"]
                .toString(),
            QStringLiteral("high"));
    }

    void compatDecoder()
    {
        openai::Decoder d;
        const QList<AgentEvent> ev = decode(d, fixture("openai_chat_stream.sse"));
        QVERIFY(d.finished());
        QCOMPARE(ev.first().type, Type::MessageStart);
        QCOMPARE(joined(ev, Type::ThinkingDelta), QStringLiteral("Short plan."));
        QCOMPARE(joined(ev, Type::TextDelta), QStringLiteral("Hello world."));
        QCOMPARE(d.stopReason(), QStringLiteral("end_turn"));
        QCOMPARE(d.usage().inputTokens, 30);
        QCOMPARE(d.usage().cacheReadTokens, 10);
        QCOMPARE(d.usage().outputTokens, 9);
        QCOMPARE(ev.last().type, Type::MessageStop);
        QCOMPARE(ev.last().usage.outputTokens, 9);
        const QJsonArray c = d.assistantContent();
        QCOMPARE(c.size(), 2);
        QCOMPARE(c[1].toObject()["text"].toString(), QStringLiteral("Hello world."));
        // Block indexes: thinking 0, text 1, both stopped.
        int stops = 0;
        for (const AgentEvent &e : ev)
            stops += e.type == Type::BlockStop;
        QCOMPARE(stops, 2);
    }

    void compatCutOffIsNotFinished()
    {
        openai::Decoder d;
        QByteArray bytes = fixture("openai_chat_stream.sse");
        bytes = bytes.left(bytes.indexOf("\"finish_reason\":\"stop\"")); // cut mid-stream
        bytes = bytes.left(bytes.lastIndexOf("data:"));
        decode(d, bytes);
        QVERIFY(!d.finished());
    }

    void compatTransport()
    {
        FakeHttpServer server;
        server.enqueue(
            {200, {{"Content-Type", "text/event-stream"}}, fixture("openai_chat_stream.sse")});
        QNetworkAccessManager nam;
        ProviderSpec spec = *findProviderSpec("deepseek");
        openai::CompatProvider p(&nam, spec);
        p.setBaseUrl(server.baseUrl());
        p.setApiKey("sk-deep");
        QVERIFY(p.isConfigured());
        const Run r = run(p.stream(request("deepseek-reasoner"), this));
        QVERIFY(r.done);
        QVERIFY(r.ok);
        QCOMPARE(r.stop, QStringLiteral("end_turn"));
        QCOMPARE(server.requests().first().path, QByteArray("/chat/completions"));
        QCOMPARE(server.requests().first().headers.value("authorization"),
                 QByteArray("Bearer sk-deep"));
    }

    void compatHttpError()
    {
        FakeHttpServer server;
        server.enqueue(
            {401,
             {},
             R"({"error":{"message":"Incorrect API key","type":"invalid_request_error"}})"});
        QNetworkAccessManager nam;
        openai::CompatProvider p(&nam, *findProviderSpec("openai"));
        p.setBaseUrl(server.baseUrl());
        p.setApiKey("bad");
        const Run r = run(p.stream(request("gpt-x"), this));
        QVERIFY(!r.ok);
        QCOMPARE(r.events.last().errorType, QStringLiteral("authentication_error"));
        QCOMPARE(r.events.last().text, QStringLiteral("Incorrect API key"));
    }

    void openRouterReasoningOnlyWhereSupported()
    {
        FakeHttpServer server;
        server.enqueue(
            {200, {{"Content-Type", "text/event-stream"}}, fixture("openai_chat_stream.sse")});
        server.enqueue(
            {200, {{"Content-Type", "text/event-stream"}}, fixture("openai_chat_stream.sse")});
        QNetworkAccessManager nam;
        openai::CompatProvider p(&nam, *findProviderSpec("openrouter"));
        p.setBaseUrl(server.baseUrl());
        p.setApiKey("sk-or");
        const ProviderSpec spec = *findProviderSpec("openrouter");
        const QJsonObject page{
            {"data", QJsonArray{QJsonObject{{"id", "a/reasoner"},
                                            {"supported_parameters", QJsonArray{"reasoning"}},
                                            {"pricing", QJsonObject{{"prompt", "0.000001"}}}},
                                QJsonObject{{"id", "b/plain"}}}}};
        p.setModels(parseModels(spec, page, nullptr));
        QVERIFY(run(p.stream(request("a/reasoner"), this)).ok);
        QVERIFY(run(p.stream(request("b/plain"), this)).ok);
        QVERIFY(QJsonDocument::fromJson(server.requests()[0].body).object().contains("reasoning"));
        QVERIFY(!QJsonDocument::fromJson(server.requests()[1].body).object().contains("reasoning"));
        QCOMPARE(SseStream::parseHttpError(500, "[]").first,
                 QStringLiteral("http_500")); // no assert
    }

    void keylessProviderNeedsModels()
    {
        QNetworkAccessManager nam;
        openai::CompatProvider p(&nam, *findProviderSpec("ollama"));
        QVERIFY(!p.isConfigured());
        ModelInfo m;
        m.id = "llama";
        p.setModels({m});
        QVERIFY(p.isConfigured());
    }

    void geminiBody()
    {
        ModelInfo thinking;
        thinking.thinking = ThinkingMode::AdaptiveOrOff;
        const QJsonObject b = gemini::buildBody(request("gemini-x"), thinking);
        QCOMPARE(
            b["systemInstruction"].toObject()["parts"].toArray()[0].toObject()["text"].toString(),
            QStringLiteral("Be brief."));
        const QJsonArray c = b["contents"].toArray();
        QCOMPARE(c.size(), 3);
        QCOMPARE(c[1].toObject()["role"].toString(), QStringLiteral("model"));
        const QJsonArray parts = c[1].toObject()["parts"].toArray();
        QCOMPARE(parts.size(), 1); // thinking not resent
        QCOMPARE(parts[0].toObject()["thoughtSignature"].toString(), QStringLiteral("GSIG"));
        QVERIFY(b["generationConfig"]
                    .toObject()["thinkingConfig"]
                    .toObject()["includeThoughts"]
                    .toBool());
        QVERIFY(!gemini::buildBody(request("g"), ModelInfo{}).contains("generationConfig"));
    }

    void geminiToolSchemas()
    {
        // As MCP servers write them (zod-to-json-schema and friends).
        const QJsonObject in{
            {"$schema", "http://json-schema.org/draft-07/schema#"},
            {"type", "object"},
            {"additionalProperties", false},
            {"properties",
             QJsonObject{
                 {"owner", QJsonObject{{"type", "string"}, {"default", "me"}}},
                 {"labels",
                  QJsonObject{{"type", "array"},
                              {"items", QJsonObject{{"type", "string"}, {"$ref", "#/x"}}}}},
                 {"due", QJsonObject{{"type", QJsonArray{"string", "null"}}, {"format", "date"}}}}},
            {"required", QJsonArray{"owner", "ghost"}}};
        ChatRequest r = request("g");
        r.tools = {{"mcp__gh__create", "Create", in}};
        const QJsonObject p = gemini::buildBody(r, ModelInfo{})["tools"]
                                  .toArray()[0]
                                  .toObject()["functionDeclarations"]
                                  .toArray()[0]
                                  .toObject()["parameters"]
                                  .toObject();
        QVERIFY(!p.contains("$schema"));
        QVERIFY(!p.contains("additionalProperties"));
        const QJsonObject props = p["properties"].toObject();
        QVERIFY(!props["owner"].toObject().contains("default"));
        QVERIFY(!props["labels"].toObject()["items"].toObject().contains("$ref"));
        QCOMPARE(props["due"].toObject()["type"].toString(), QStringLiteral("string"));
        QVERIFY(props["due"].toObject()["nullable"].toBool());
        QCOMPARE(p["required"].toArray(), QJsonArray{"owner"});
    }

    void geminiDecoder()
    {
        gemini::Decoder d;
        const QList<AgentEvent> ev = decode(d, fixture("gemini_stream.sse"));
        QVERIFY(d.finished());
        QCOMPARE(joined(ev, Type::ThinkingDelta), QStringLiteral("Considering the greeting."));
        QCOMPARE(joined(ev, Type::TextDelta), QStringLiteral("Hi there."));
        QCOMPARE(d.stopReason(), QStringLiteral("end_turn"));
        QCOMPARE(d.usage().inputTokens, 30);
        QCOMPARE(d.usage().outputTokens, 24);
        const QJsonArray c = d.assistantContent();
        QCOMPARE(c[1].toObject()["thoughtSignature"].toString(), QStringLiteral("GSIG"));
    }

    void geminiTransport()
    {
        FakeHttpServer server;
        server.enqueue(
            {200, {{"Content-Type", "text/event-stream"}}, fixture("gemini_stream.sse")});
        QNetworkAccessManager nam;
        gemini::Provider p(&nam, server.baseUrl());
        p.setApiKey("AIza-test");
        const Run r = run(p.stream(request("gemini-2.5-pro"), this));
        QVERIFY(r.done);
        QVERIFY(r.ok);
        QCOMPARE(server.requests().first().path,
                 QByteArray("/v1beta/models/gemini-2.5-pro:streamGenerateContent?alt=sse"));
        QCOMPARE(server.requests().first().headers.value("x-goog-api-key"),
                 QByteArray("AIza-test"));
    }

    static QJsonArray toolHistory()
    {
        return QJsonArray{
            QJsonObject{{"role", "user"}, {"content", "go"}},
            QJsonObject{
                {"role", "assistant"},
                {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "Looking."}},
                                       QJsonObject{{"type", "tool_use"},
                                                   {"id", "call_1"},
                                                   {"name", "read_file"},
                                                   {"input", QJsonObject{{"path", "a.txt"}}}}}}},
            QJsonObject{
                {"role", "user"},
                {"content", QJsonArray{QJsonObject{{"type", "tool_result"},
                                                   {"tool_use_id", "call_1"},
                                                   {"content", "hello"}},
                                       QJsonObject{{"type", "text"}, {"text", "thanks"}}}}}};
    }

    void compatToolCalls()
    {
        ChatRequest r;
        r.model = "gpt-x";
        r.messages = toolHistory();
        r.tools = {{"read_file", "Read", QJsonObject{{"type", "object"}}}};
        const QJsonObject b = openai::buildBody(r, openai::compatOptionsFor("openai"));
        QCOMPARE(b["tools"].toArray()[0].toObject()["function"].toObject()["name"].toString(),
                 QStringLiteral("read_file"));
        const QJsonArray m = b["messages"].toArray();
        QCOMPARE(m.size(), 4); // user, assistant+tool_calls, tool, user
        const QJsonObject call = m[1].toObject()["tool_calls"].toArray()[0].toObject();
        QCOMPARE(call["id"].toString(), QStringLiteral("call_1"));
        QCOMPARE(call["function"].toObject()["arguments"].toString(),
                 QStringLiteral("{\"path\":\"a.txt\"}"));
        QCOMPARE(m[2].toObject()["role"].toString(), QStringLiteral("tool"));
        QCOMPARE(m[2].toObject()["tool_call_id"].toString(), QStringLiteral("call_1"));
        QCOMPARE(m[3].toObject()["content"].toString(), QStringLiteral("thanks"));

        openai::Decoder d;
        decode(d, fixture("openai_tool_calls.sse"));
        QVERIFY(d.finished());
        QCOMPARE(d.stopReason(), QStringLiteral("tool_use"));
        const QJsonObject use = d.assistantContent()[0].toObject();
        QCOMPARE(use["type"].toString(), QStringLiteral("tool_use"));
        QCOMPARE(use["id"].toString(), QStringLiteral("call_1"));
        QCOMPARE(use["input"].toObject()["path"].toString(), QStringLiteral("a.txt"));
    }

    void geminiFunctionCalls()
    {
        ChatRequest r;
        r.model = "gemini-x";
        r.messages = toolHistory();
        r.tools = {{"read_file", "Read", QJsonObject{{"type", "object"}}}};
        const QJsonObject b = gemini::buildBody(r, ModelInfo{});
        QCOMPARE(b["tools"].toArray()[0].toObject()["functionDeclarations"].toArray().size(), 1);
        const QJsonArray c = b["contents"].toArray();
        QCOMPARE(c[1].toObject()["parts"]
                     .toArray()[1]
                     .toObject()["functionCall"]
                     .toObject()["name"]
                     .toString(),
                 QStringLiteral("read_file"));
        const QJsonArray userParts = c[2].toObject()["parts"].toArray();
        const QJsonObject resp = userParts[0].toObject()["functionResponse"].toObject();
        QCOMPARE(resp["name"].toString(), QStringLiteral("read_file"));
        QCOMPARE(resp["response"].toObject()["result"].toString(), QStringLiteral("hello"));
        QCOMPARE(userParts[1].toObject()["text"].toString(), QStringLiteral("thanks"));

        gemini::Decoder d;
        decode(d, fixture("gemini_function_call.sse"));
        QVERIFY(d.finished());
        QCOMPARE(d.stopReason(), QStringLiteral("tool_use"));
        const QJsonObject use = d.assistantContent()[0].toObject();
        QCOMPARE(use["name"].toString(), QStringLiteral("glob"));
        QCOMPARE(use["input"].toObject()["pattern"].toString(), QStringLiteral("**/*.cpp"));
        QCOMPARE(use["thoughtSignature"].toString(), QStringLiteral("FSIG"));
        QVERIFY(!use["id"].toString().isEmpty());
    }

    void historyAcrossProviders()
    {
        QList<MessageRecord> msgs(3);
        msgs[0].role = "user";
        msgs[0].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "q"}}};
        msgs[1].role = "assistant";
        msgs[1].provider = "anthropic";
        msgs[1].content =
            QJsonArray{QJsonObject{{"type", "thinking"}, {"thinking", "x"}, {"signature", "S"}},
                       QJsonObject{{"type", "text"}, {"text", "a"}}};
        msgs[2].role = "user";
        msgs[2].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "q2"}}};

        // Same provider: verbatim, signature kept.
        QJsonArray h = SessionManager::buildHistory(msgs, "anthropic");
        QCOMPARE(h[1].toObject()["content"].toArray().size(), 2);
        // Other provider: text only.
        h = SessionManager::buildHistory(msgs, "google");
        const QJsonArray c = h[1].toObject()["content"].toArray();
        QCOMPARE(c.size(), 1);
        QCOMPARE(c[0].toObject().keys(), QStringList({"text", "type"}));
        // An assistant turn without text disappears; the user turns merge.
        msgs[1].content = QJsonArray{QJsonObject{{"type", "thinking"}, {"thinking", "x"}}};
        h = SessionManager::buildHistory(msgs, "google");
        QCOMPARE(h.size(), 1);
        QCOMPARE(h[0].toObject()["content"].toArray().size(), 2);
    }
};

QTEST_MAIN(TestChatProviders)
#include "test_chat_providers.moc"
