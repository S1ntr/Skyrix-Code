#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkRequest>
#include <QUrlQuery>
#include <QtTest>

#include "app/ProvidersController.h"
#include "providers/ProviderCatalog.h"
#include "providers/SseParser.h"
#include "providers/anthropic/AnthropicDecoder.h"
#include "providers/anthropic/AnthropicRequest.h"

using namespace skyrix;
using Type = AgentEvent::Type;

class TestAnthropic : public QObject {
    Q_OBJECT

    static QList<AgentEvent> decodeFixture(anthropic::Decoder &d)
    {
        QFile f(QFINDTESTDATA("fixtures/anthropic_tool_turn.sse"));
        if (!f.open(QIODevice::ReadOnly))
            qFatal("fixture missing");
        SseParser p;
        QList<AgentEvent> events;
        for (const SseEvent &e : p.feed(f.readAll()))
            events += d.consume(e);
        return events;
    }

private slots:
    void decodesFullToolTurn()
    {
        anthropic::Decoder d;
        const auto events = decodeFixture(d);
        QVERIFY(d.finished());
        QVERIFY(!d.failed());
        QCOMPARE(d.stopReason(), QStringLiteral("tool_use"));
        QCOMPARE(d.messageId(), QStringLiteral("msg_01"));
        QCOMPARE(d.usage().inputTokens, 1200);
        QCOMPARE(d.usage().outputTokens, 87);
        QCOMPARE(d.usage().cacheReadTokens, 800);

        QString text;
        for (const auto &e : events)
            if (e.type == Type::TextDelta)
                text += e.text;
        QCOMPARE(text, QStringLiteral("Let me read the file — ok."));

        auto tool = std::find_if(events.begin(), events.end(), [](const AgentEvent &e) {
            return e.type == Type::BlockStop && e.blockKind == "tool_use";
        });
        QVERIFY(tool != events.end());
        QCOMPARE(tool->toolId, QStringLiteral("toolu_01"));
        QCOMPARE(tool->toolName, QStringLiteral("read_file"));
        QVERIFY(tool->inputValid);
        QCOMPARE(tool->input.value("path").toString(), QStringLiteral("src/main.cpp"));
        QCOMPARE(events.last().type, Type::MessageStop);
    }

    void resendContentKeepsEmptyThinkingAndUnknownBlocks()
    {
        anthropic::Decoder d;
        decodeFixture(d);
        const QJsonArray content = d.assistantContent();
        QCOMPARE(content.size(), 4);
        const QJsonObject thinking = content[0].toObject();
        QCOMPARE(thinking.value("type").toString(), QStringLiteral("thinking"));
        QCOMPARE(thinking.value("thinking").toString(), QString()); // display omitted
        QCOMPARE(thinking.value("signature").toString(), QStringLiteral("EqQBCkYIBxgCKkA"));
        QCOMPARE(content[1].toObject().value("text").toString(),
                 QStringLiteral("Let me read the file — ok."));
        QCOMPARE(content[2].toObject().value("input").toObject().value("path").toString(),
                 QStringLiteral("src/main.cpp"));
        QCOMPARE(content[3].toObject().value("type").toString(), QStringLiteral("future_block"));
        QCOMPARE(content[3].toObject().value("payload").toObject().value("x").toInt(), 1);
    }

    void cancelledTurnDropsOpenBlocks()
    {
        anthropic::Decoder d;
        SseParser p;
        const QByteArray partial =
            "event: message_start\ndata: "
            "{\"type\":\"message_start\",\"message\":{\"id\":\"m\",\"usage\":{}}}\n\n"
            "event: content_block_start\ndata: "
            "{\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":"
            "\"thinking\",\"thinking\":\"\"}}\n\n"
            "event: content_block_delta\ndata: "
            "{\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"thinking_delta\","
            "\"thinking\":\"hmm\"}}\n\n";
        for (const auto &e : p.feed(partial))
            d.consume(e);
        QVERIFY(!d.finished());
        QVERIFY(d.assistantContent().isEmpty()); // unsigned partial thinking never resent
    }

    void midStreamErrorNotRetryableAfterContent()
    {
        anthropic::Decoder d;
        SseParser p;
        auto run = [&](const QByteArray &bytes) {
            QList<AgentEvent> out;
            for (const auto &e : p.feed(bytes))
                out += d.consume(e);
            return out;
        };
        auto early = anthropic::Decoder();
        const auto before = [&] {
            SseParser q;
            QList<AgentEvent> out;
            for (const auto &e : q.feed("event: error\ndata: "
                                        "{\"type\":\"error\",\"error\":{\"type\":\"overloaded_"
                                        "error\",\"message\":\"Overloaded\"}}\n\n"))
                out += early.consume(e);
            return out;
        }();
        QCOMPARE(before.size(), 1);
        QVERIFY(before[0].retryable);

        run("event: content_block_start\ndata: "
            "{\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\","
            "\"text\":\"\"}}\n\n");
        const auto after = run("event: error\ndata: "
                               "{\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\","
                               "\"message\":\"Overloaded\"}}\n\n");
        QCOMPARE(after.size(), 1);
        QCOMPARE(after[0].type, Type::Error);
        QCOMPARE(after[0].errorType, QStringLiteral("overloaded_error"));
        QVERIFY(!after[0].retryable);
        QVERIFY(d.failed());
    }

    void requestFollowsModelRules()
    {
        ChatRequest r;
        r.model = "claude-opus-5-5";
        r.system = "You are Skyrix.";
        r.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "hi"}}};
        r.effort = "xhigh";
        r.tools = {{"read_file", "Read a file", QJsonObject{{"type", "object"}}}};
        QFile f(QFINDTESTDATA("fixtures/anthropic_models.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QString cursor;
        const auto models = parseModels(*findProviderSpec("anthropic"),
                                        QJsonDocument::fromJson(f.readAll()).object(), &cursor);
        QCOMPARE(models.size(), 2);
        QCOMPARE(cursor, QStringLiteral("claude-haiku-4-5"));
        const ModelInfo opus = models[0];
        QCOMPARE(opus.contextWindow, 1000000);
        QCOMPARE(opus.maxOutputTokens, 128000);
        QCOMPARE(opus.thinking, ThinkingMode::AdaptiveOnly);
        QCOMPARE(opus.effortLevels.size(), 5);
        QCOMPARE(models[1].contextWindow, 200000);
        QCOMPARE(models[1].thinking, ThinkingMode::Budget);
        QVERIFY(!models[1].supportsEffort);
        const QJsonObject body = anthropic::buildBody(r, opus);

        QVERIFY(body.value("stream").toBool());
        QCOMPARE(body.value("max_tokens").toInteger(), 64000);
        QVERIFY(!body.contains("temperature"));
        QVERIFY(!body.contains("top_p"));
        QVERIFY(!body.contains("top_k"));
        QVERIFY(!body.contains("tool_choice"));
        const QJsonObject thinking = body.value("thinking").toObject();
        QCOMPARE(thinking.value("type").toString(), QStringLiteral("adaptive"));
        QVERIFY(!thinking.contains("budget_tokens"));
        QCOMPARE(thinking.value("display").toString(), QStringLiteral("summarized"));
        QCOMPARE(body.value("output_config").toObject().value("effort").toString(),
                 QStringLiteral("xhigh"));
        QCOMPARE(body.value("cache_control").toObject().value("type").toString(),
                 QStringLiteral("ephemeral"));
        QVERIFY(
            body.value("tools").toArray()[0].toObject().value("eager_input_streaming").toBool());

        // Unknown effort falls back to an explicit valid level, never omitted.
        r.effort = "turbo";
        const QJsonObject b2 = anthropic::buildBody(r, opus);
        QCOMPARE(b2.value("output_config").toObject().value("effort").toString(),
                 QStringLiteral("high"));

        // Model without effort / adaptive support: neither field is sent.
        const QJsonObject b3 = anthropic::buildBody(r, models[1]);
        QVERIFY(!b3.contains("output_config"));
        QVERIFY(!b3.contains("thinking"));
        QCOMPARE(b3.value("max_tokens").toInteger(), 64000);

        // "off": disabled only where the model allows it; an adaptive-only model keeps it.
        r.effort = "off";
        QCOMPARE(
            anthropic::buildBody(r, opus).value("thinking").toObject().value("type").toString(),
            QStringLiteral("adaptive"));
        ModelInfo optional = opus;
        optional.thinking = ThinkingMode::AdaptiveOrOff;
        const QJsonObject b4 = anthropic::buildBody(r, optional);
        QCOMPARE(b4.value("thinking").toObject().value("type").toString(),
                 QStringLiteral("disabled"));
        QVERIFY(!b4.contains("output_config"));

        // What the composer offers for each kind of model.
        QCOMPARE(ProvidersController::thinkingOf(opus, "anthropic").value("kind").toString(),
                 QString("levels"));
        QVERIFY(!ProvidersController::thinkingOf(opus, "anthropic").value("off").toBool());
        QVERIFY(ProvidersController::thinkingOf(optional, "anthropic").value("off").toBool());
        ModelInfo toggle = optional;
        toggle.supportsEffort = false;
        toggle.effortLevels.clear();
        QCOMPARE(ProvidersController::thinkingOf(toggle, "anthropic").value("kind").toString(),
                 QString("toggle"));
        QCOMPARE(ProvidersController::thinkingOf(toggle, "google").value("kind").toString(),
                 QString("fixed")); // only the Anthropic request can switch it off
        QCOMPARE(ProvidersController::thinkingOf(models[1], "anthropic").value("kind").toString(),
                 QString("none"));
    }

    // The user's own Anthropic-compatible server: Messages API paths, x-api-key, models
    // parsed like Anthropic's and owned by that provider.
    void customAnthropicProvider()
    {
        setCustomProviders({});
        const QString id = addCustomProvider("Gateway", true, "anthropic");
        const ProviderSpec *spec = findProviderSpec(id);
        QVERIFY(spec);
        QVERIFY(spec->anthropicApi);
        QVERIFY(spec->chatPath.isEmpty());
        QCOMPARE(spec->modelsPath, QString("/v1/models"));
        QCOMPARE(spec->auth, AuthStyle::AnthropicKey);
        QVERIFY(speaksAnthropic(id));
        QVERIFY(speaksAnthropic("anthropic"));
        QVERIFY(!speaksAnthropic("openai"));
        const QJsonObject page{
            {"data", QJsonArray{QJsonObject{{"id", "claude-x"}, {"display_name", "Claude X"}}}},
            {"has_more", true},
            {"last_id", "claude-x"}};
        QString cursor;
        const auto models = parseModels(*spec, page, &cursor);
        QCOMPARE(models.size(), 1);
        QCOMPARE(models[0].provider, id);
        QCOMPARE(cursor, QString("claude-x"));
        QCOMPARE(nextPageQuery(*spec, cursor).queryItemValue("after_id"), QString("claude-x"));
        const QNetworkRequest req =
            authorizedRequest(*spec, spec->modelsPath, "k", {}, "https://gw.example.com/");
        QCOMPARE(req.url().toString(), QString("https://gw.example.com/v1/models"));
        QCOMPARE(req.rawHeader("x-api-key"), QByteArray("k"));

        // Without a key: no auth header; an OpenAI one stays on Chat Completions.
        QCOMPARE(findProviderSpec(addCustomProvider("Local", false, "anthropic"))->auth,
                 AuthStyle::None);
        const ProviderSpec *oa = findProviderSpec(addCustomProvider("vLLM", true));
        QVERIFY(!oa->anthropicApi);
        QCOMPARE(oa->chatPath, QString("/chat/completions"));
        // Saved and loaded again (app start) it keeps its API.
        const QJsonArray saved = customProviders();
        setCustomProviders(saved);
        QVERIFY(findProviderSpec(id)->anthropicApi);
        setCustomProviders({});
    }

    void headersNeverContainKey()
    {
        for (const auto &h : anthropic::baseHeaders())
            QVERIFY(h.first != "x-api-key" && h.first != "authorization");
    }
};

QTEST_APPLESS_MAIN(TestAnthropic)
#include "test_anthropic.moc"
