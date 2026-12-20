#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QtTest>

#include "FakeHttpServer.h"
#include "app/SessionManager.h"
#include "providers/ProviderCatalog.h"
#include "providers/SseParser.h"
#include "providers/SseStream.h"
#include "providers/google/Gemini.h"
#include "providers/openai/ChatCompletions.h"
#include "providers/openai/Responses.h"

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

    // A model on the user's own machine or network (slow to read a long prompt).
    void localProviders()
    {
        QNetworkAccessManager nam;
        QVERIFY(openai::CompatProvider(&nam, *findProviderSpec("ollama")).isLocal());
        QVERIFY(openai::CompatProvider(&nam, *findProviderSpec("lmstudio")).isLocal());
        openai::CompatProvider remote(&nam, *findProviderSpec("deepseek"));
        QVERIFY(!remote.isLocal());
        for (const char *url :
             {"http://localhost:8000/v1", "http://192.168.1.20:8000/v1", "http://10.0.0.5/v1",
              "http://[::1]:8080", "http://gpu-box.local/v1"}) {
            remote.setBaseUrl(QString::fromLatin1(url));
            QVERIFY2(remote.isLocal(), url);
        }
        remote.setBaseUrl("https://api.example.com/v1");
        QVERIFY(!remote.isLocal());
    }

    // Nothing arrives while a local model reads the prompt: the first output gets its own,
    // longer wait; once the answer flows the usual silence limit applies.
    void firstOutputWaitsLonger()
    {
        FakeHttpServer server;
        FakeHttpServer::Response reading{200, {}, {}};
        reading.stall = true;
        server.enqueue(reading);
        QNetworkAccessManager nam;
        TransportOptions o;
        o.maxRetries = 0;
        o.inactivityTimeoutMs = 150;
        o.firstOutputTimeoutMs = 60000 * 2; // reported in minutes
        auto *s = new SseStream(
            &nam, QNetworkRequest(QUrl(server.baseUrl() + "/v1/chat")), "{}",
            [] { return std::make_unique<openai::Decoder>(); }, o, this);
        bool done = false;
        QString error;
        connect(s, &ProviderStream::event, this, [&error](const AgentEvent &e) {
            if (e.type == Type::Error)
                error = e.text;
        });
        connect(s, &ProviderStream::finished, this, [&done] { done = true; });
        s->start();
        QTest::qWait(600); // well past the silence limit
        QVERIFY(!done);
        s->cancel();

        FakeHttpServer::Response writing{200, {}, ": started\n\n"};
        writing.stall = true;
        server.enqueue(writing);
        done = false;
        auto *w = new SseStream(
            &nam, QNetworkRequest(QUrl(server.baseUrl() + "/v1/chat")), "{}",
            [] { return std::make_unique<openai::Decoder>(); }, o, this);
        connect(w, &ProviderStream::event, this, [&error](const AgentEvent &e) {
            if (e.type == Type::Error)
                error = e.text;
        });
        connect(w, &ProviderStream::finished, this, [&done] { done = true; });
        w->start();
        QTRY_VERIFY_WITH_TIMEOUT(done, 3000);
        QCOMPARE(error, QStringLiteral("The provider stopped responding."));

        o.firstOutputTimeoutMs = 300;
        o.inactivityTimeoutMs = 100;
        FakeHttpServer::Response silent{200, {}, {}};
        silent.stall = true;
        server.enqueue(silent);
        done = false;
        auto *q = new SseStream(
            &nam, QNetworkRequest(QUrl(server.baseUrl() + "/v1/chat")), "{}",
            [] { return std::make_unique<openai::Decoder>(); }, o, this);
        connect(q, &ProviderStream::event, this, [&error](const AgentEvent &e) {
            if (e.type == Type::Error)
                error = e.text;
        });
        connect(q, &ProviderStream::finished, this, [&done] { done = true; });
        q->start();
        QTRY_VERIFY_WITH_TIMEOUT(done, 3000);
        QVERIFY2(error.contains("did not start answering"), qPrintable(error));
    }

    // LM Studio's own list: the context a loaded model runs with, no embedding models.
    void lmStudioModels()
    {
        const QJsonObject page = QJsonDocument::fromJson(R"({"data":[
            {"id":"inkling-2-mini","type":"vlm","state":"loaded","loaded_context_length":91904,
             "max_context_length":1048576},
            {"id":"qwen-coder","type":"llm","state":"not-loaded","max_context_length":131072},
            {"id":"nomic-embed","type":"embeddings","state":"not-loaded"}]})")
                                     .object();
        const QList<ModelInfo> m = parseModels(*findProviderSpec("lmstudio"), page, nullptr);
        QCOMPARE(m.size(), 2);
        QCOMPARE(m[0].contextWindow, qint64(91904));
        QVERIFY(m[0].supportsVision);
        QCOMPARE(m[1].contextWindow, qint64(0)); // not loaded: unknown, not its maximum
        QVERIFY(m[1].visionKnown && !m[1].supportsVision);
        QCOMPARE(findProviderSpec("lmstudio")->modelsPath, QString("/api/v0/models"));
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

    // --- OpenAI Responses API ---------------------------------------------------

    static QJsonArray responsesHistory()
    {
        const QJsonObject reasoning{{"id", "rs_0"},
                                    {"type", "reasoning"},
                                    {"summary", QJsonArray()},
                                    {"encrypted_content", "E0"}};
        return QJsonArray{
            QJsonObject{{"role", "user"},
                        {"content",
                         QJsonArray{QJsonObject{{"type", "text"}, {"text", "look"}},
                                    QJsonObject{{"type", "image"},
                                                {"source", QJsonObject{{"type", "base64"},
                                                                       {"media_type", "image/png"},
                                                                       {"data", "AAAA"}}}}}}},
            QJsonObject{{"role", "assistant"},
                        {"content",
                         QJsonArray{QJsonObject{{"type", "thinking"}, {"thinking", "plan"}},
                                    QJsonObject{{"type", "openai_reasoning"}, {"item", reasoning}},
                                    QJsonObject{{"type", "text"}, {"text", "Reading."}},
                                    QJsonObject{{"type", "tool_use"},
                                                {"id", "call_x"},
                                                {"name", "read_file"},
                                                {"input", QJsonObject{{"path", "a"}}}}}}},
            QJsonObject{{"role", "user"},
                        {"content", QJsonArray{QJsonObject{{"type", "tool_result"},
                                                           {"tool_use_id", "call_x"},
                                                           {"content", "data"}},
                                               QJsonObject{{"type", "text"}, {"text", "next"}}}}}};
    }

    void responsesBody()
    {
        ChatRequest r;
        r.model = "gpt-5";
        r.system = "Be brief.";
        r.messages = responsesHistory();
        r.tools = {ToolSpec{"read_file", "Reads a file", QJsonObject{{"type", "object"}}}};
        r.maxTokens = 64000;
        ModelInfo plain; // nothing known: no reasoning, no output limit
        QJsonObject b = openai::buildResponsesBody(r, plain);
        QCOMPARE(b["model"].toString(), QStringLiteral("gpt-5"));
        QCOMPARE(b["instructions"].toString(), QStringLiteral("Be brief."));
        QCOMPARE(b["store"].toBool(true), false);
        QVERIFY(b["stream"].toBool());
        QVERIFY(!b.contains("reasoning"));
        QVERIFY(!b.contains("max_output_tokens"));
        QVERIFY(!b.contains("include"));
        const QJsonObject tool = b["tools"].toArray()[0].toObject();
        QCOMPARE(tool["type"].toString(), QStringLiteral("function"));
        QCOMPARE(tool["name"].toString(), QStringLiteral("read_file"));
        QCOMPARE(tool["parameters"].toObject()["type"].toString(), QStringLiteral("object"));
        QCOMPARE(tool["strict"].toBool(true), false);
        QVERIFY(!tool.contains("function"));

        const QJsonArray in = b["input"].toArray();
        QCOMPARE(in.size(), 6);
        // user: text + picture as content parts
        const QJsonArray parts = in[0].toObject()["content"].toArray();
        QCOMPARE(parts[0].toObject()["type"].toString(), QStringLiteral("input_text"));
        QCOMPARE(parts[1].toObject()["type"].toString(), QStringLiteral("input_image"));
        QCOMPARE(parts[1].toObject()["image_url"].toString(),
                 QStringLiteral("data:image/png;base64,AAAA"));
        // assistant: reasoning item verbatim (thinking text not resent), text, call
        QCOMPARE(in[1].toObject()["type"].toString(), QStringLiteral("reasoning"));
        QCOMPARE(in[1].toObject()["encrypted_content"].toString(), QStringLiteral("E0"));
        QCOMPARE(in[2].toObject()["role"].toString(), QStringLiteral("assistant"));
        QCOMPARE(in[2].toObject()["content"].toString(), QStringLiteral("Reading."));
        QCOMPARE(in[3].toObject()["type"].toString(), QStringLiteral("function_call"));
        QCOMPARE(in[3].toObject()["call_id"].toString(), QStringLiteral("call_x"));
        QCOMPARE(QJsonDocument::fromJson(in[3].toObject()["arguments"].toString().toUtf8())
                     .object()["path"]
                     .toString(),
                 QStringLiteral("a"));
        // user: tool output first, then the text
        QCOMPARE(in[4].toObject()["type"].toString(), QStringLiteral("function_call_output"));
        QCOMPARE(in[4].toObject()["call_id"].toString(), QStringLiteral("call_x"));
        QCOMPARE(in[4].toObject()["output"].toString(), QStringLiteral("data"));
        QCOMPARE(in[5].toObject()["content"].toArray()[0].toObject()["text"].toString(),
                 QStringLiteral("next"));

        // Effort and the output limit only from the model's metadata.
        ModelInfo reasoner;
        reasoner.supportsEffort = true;
        reasoner.effortLevels = {"low", "medium", "high"};
        reasoner.maxOutputTokens = 32000;
        r.effort = "max"; // not offered: falls back to high
        b = openai::buildResponsesBody(r, reasoner);
        QCOMPARE(b["reasoning"].toObject()["effort"].toString(), QStringLiteral("high"));
        QCOMPARE(b["reasoning"].toObject()["summary"].toString(), QStringLiteral("auto"));
        QCOMPARE(b["max_output_tokens"].toInteger(), 32000);
        QCOMPARE(b["include"].toArray()[0].toString(),
                 QStringLiteral("reasoning.encrypted_content"));
        r.effort = "off";
        QVERIFY(!openai::buildResponsesBody(r, reasoner).contains("reasoning"));
    }

    void responsesDecoderText()
    {
        openai::ResponsesDecoder d;
        const QList<AgentEvent> ev = decode(d, fixture("openai_responses_text.sse"));
        QVERIFY(d.finished());
        QCOMPARE(ev.first().type, Type::MessageStart);
        QCOMPARE(ev.first().model, QStringLiteral("gpt-5"));
        QCOMPARE(joined(ev, Type::ThinkingDelta),
                 QStringLiteral("Look at the file.\n\nThen answer."));
        QCOMPARE(joined(ev, Type::TextDelta), QStringLiteral("Hello world."));
        QCOMPARE(d.stopReason(), QStringLiteral("end_turn"));
        QCOMPARE(d.usage().inputTokens, 30);
        QCOMPARE(d.usage().cacheReadTokens, 10);
        QCOMPARE(d.usage().outputTokens, 9);
        QCOMPARE(ev.last().type, Type::MessageStop);
        int starts = 0, stops = 0;
        for (const AgentEvent &e : ev) {
            starts += e.type == Type::BlockStart;
            stops += e.type == Type::BlockStop;
        }
        QCOMPARE(starts, 2); // one thinking block (two summary parts), one text block
        QCOMPARE(stops, 2);
        const QJsonArray c = d.assistantContent();
        QCOMPARE(c.size(), 3);
        QCOMPARE(c[0].toObject()["type"].toString(), QStringLiteral("thinking"));
        QCOMPARE(c[1].toObject()["type"].toString(), QStringLiteral("openai_reasoning"));
        QCOMPARE(c[1].toObject()["item"].toObject()["encrypted_content"].toString(),
                 QStringLiteral("ENC123"));
        QCOMPARE(c[2].toObject()["text"].toString(), QStringLiteral("Hello world."));
    }

    void responsesDecoderToolsRoundTrip()
    {
        openai::ResponsesDecoder d;
        const QList<AgentEvent> ev = decode(d, fixture("openai_responses_tools.sse"));
        QVERIFY(d.finished());
        QCOMPARE(d.stopReason(), QStringLiteral("tool_use"));
        QStringList names;
        for (const AgentEvent &e : ev)
            if (e.type == Type::BlockStart && e.blockKind == QLatin1String("tool_use"))
                names << e.toolName;
        QCOMPARE(names, QStringList({"read_file", "list_dir"}));
        const QJsonArray c = d.assistantContent();
        QCOMPARE(c.size(), 3); // reasoning without summary: only the item
        QCOMPARE(c[0].toObject()["type"].toString(), QStringLiteral("openai_reasoning"));
        QCOMPARE(c[1].toObject()["id"].toString(), QStringLiteral("call_a"));
        QCOMPARE(c[1].toObject()["input"].toObject()["path"].toString(), QStringLiteral("a.txt"));
        QCOMPARE(c[2].toObject()["id"].toString(), QStringLiteral("call_b"));

        // The stored turn goes back in the order it came: reasoning, then both calls.
        ChatRequest r;
        r.model = "gpt-5";
        r.messages =
            QJsonArray{QJsonObject{{"role", "user"}, {"content", "go"}},
                       QJsonObject{{"role", "assistant"}, {"content", c}},
                       QJsonObject{{"role", "user"},
                                   {"content", QJsonArray{QJsonObject{{"type", "tool_result"},
                                                                      {"tool_use_id", "call_a"},
                                                                      {"content", "A"}},
                                                          QJsonObject{{"type", "tool_result"},
                                                                      {"tool_use_id", "call_b"},
                                                                      {"content", "B"}}}}}};
        const QJsonArray in = openai::buildResponsesBody(r, ModelInfo())["input"].toArray();
        QCOMPARE(in.size(), 6);
        QCOMPARE(in[0].toObject()["content"].toString(), QStringLiteral("go"));
        QCOMPARE(in[1].toObject()["encrypted_content"].toString(), QStringLiteral("ENC2"));
        QCOMPARE(in[2].toObject()["call_id"].toString(), QStringLiteral("call_a"));
        QCOMPARE(in[3].toObject()["call_id"].toString(), QStringLiteral("call_b"));
        QCOMPARE(in[4].toObject()["output"].toString(), QStringLiteral("A"));
        QCOMPARE(in[5].toObject()["output"].toString(), QStringLiteral("B"));
    }

    void responsesIncompleteAndFailed()
    {
        openai::ResponsesDecoder d;
        decode(d, fixture("openai_responses_end.sse"));
        QVERIFY(d.finished());
        QCOMPARE(d.stopReason(), QStringLiteral("max_tokens"));
        QCOMPARE(d.assistantContent()[0].toObject()["text"].toString(), QStringLiteral("Partial"));

        // A failed response is an error, retryable while nothing was shown.
        openai::ResponsesDecoder f;
        auto event = [](const QJsonObject &o) {
            SseEvent e;
            e.data = QJsonDocument(o).toJson(QJsonDocument::Compact);
            return e;
        };
        f.consume(event({{"type", "response.created"}, {"response", QJsonObject{{"id", "r"}}}}));
        const QList<AgentEvent> ev = f.consume(
            event({{"type", "response.failed"},
                   {"response", QJsonObject{{"error", QJsonObject{{"code", "rate_limit_exceeded"},
                                                                  {"message", "Slow down"}}}}}}));
        QCOMPARE(ev.size(), 1);
        QCOMPARE(ev[0].type, Type::Error);
        QCOMPARE(ev[0].errorType, QStringLiteral("rate_limit_error"));
        QCOMPARE(ev[0].text, QStringLiteral("Slow down"));
        QVERIFY(ev[0].retryable);
        QVERIFY(!f.finished());
        const QList<AgentEvent> ev2 =
            f.consume(event({{"type", "error"}, {"code", "server_error"}, {"message", "Oops"}}));
        QCOMPARE(ev2[0].errorType, QStringLiteral("overloaded_error"));
        QVERIFY(ev2[0].retryable);
        // A request the API rejects is not sent again.
        const QList<AgentEvent> ev3 = f.consume(event(
            {{"type", "error"}, {"code", "context_length_exceeded"}, {"message", "Too long"}}));
        QVERIFY(!ev3[0].retryable);
    }

    void responsesTransport()
    {
        FakeHttpServer server;
        server.enqueue(
            {200, {{"Content-Type", "text/event-stream"}}, fixture("openai_responses_text.sse")});
        QNetworkAccessManager nam;
        openai::ResponsesProvider p(&nam, *findProviderSpec("openai"));
        p.setBaseUrl(server.baseUrl());
        p.setApiKey("sk-oa");
        QVERIFY(p.isConfigured());
        QCOMPARE(p.id(), QStringLiteral("openai"));
        const Run r = run(p.stream(request("gpt-5"), this));
        QVERIFY(r.done);
        QVERIFY(r.ok);
        QCOMPARE(r.stop, QStringLiteral("end_turn"));
        QCOMPARE(r.content.size(), 3);
        QCOMPARE(server.requests().first().path, QByteArray("/v1/responses"));
        QCOMPARE(server.requests().first().headers.value("authorization"),
                 QByteArray("Bearer sk-oa"));
        const QJsonObject body = QJsonDocument::fromJson(server.requests().first().body).object();
        QVERIFY(body.contains("input"));
        QVERIFY(!body.contains("messages"));
    }

    void responsesReasoningStaysWithOpenAi()
    {
        QList<MessageRecord> msgs(2);
        msgs[0].role = "user";
        msgs[0].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "q"}}};
        msgs[1].role = "assistant";
        msgs[1].provider = "openai";
        msgs[1].content = QJsonArray{
            QJsonObject{{"type", "openai_reasoning"},
                        {"item", QJsonObject{{"type", "reasoning"}, {"encrypted_content", "E"}}}},
            QJsonObject{{"type", "text"}, {"text", "a"}}};
        QCOMPARE(
            SessionManager::buildHistory(msgs, "openai")[1].toObject()["content"].toArray().size(),
            2);
        // Another provider never sees the item.
        const QJsonArray c =
            SessionManager::buildHistory(msgs, "anthropic")[1].toObject()["content"].toArray();
        QCOMPARE(c.size(), 1);
        QCOMPARE(c[0].toObject()["type"].toString(), QStringLiteral("text"));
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
