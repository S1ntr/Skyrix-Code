#include "providers/google/Gemini.h"

#include <QHash>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

namespace skyrix::gemini {

namespace {

QString mapFinish(const QString &reason)
{
    if (reason == QLatin1String("STOP"))
        return QStringLiteral("end_turn");
    if (reason == QLatin1String("MAX_TOKENS"))
        return QStringLiteral("max_tokens");
    if (reason == QLatin1String("SAFETY") || reason == QLatin1String("RECITATION") ||
        reason == QLatin1String("PROHIBITED_CONTENT") || reason == QLatin1String("BLOCKLIST") ||
        reason == QLatin1String("SPII") || reason == QLatin1String("IMAGE_SAFETY"))
        return QStringLiteral("refusal");
    return reason.toLower();
}

QNetworkRequest request(const QString &base, const QString &path, const QString &key,
                        const QUrlQuery &query = {})
{
    QUrl url(base + path);
    if (!query.isEmpty())
        url.setQuery(query);
    QNetworkRequest req(url);
    req.setRawHeader("x-goog-api-key", key.toUtf8());
    return req;
}

} // namespace

QJsonObject schema(const QJsonObject &in)
{
    // Gemini takes an OpenAPI subset: other JSON Schema keys ($schema, additionalProperties,
    // $ref, default, …, common in MCP tools) make it refuse the whole request.
    static const QStringList keep = {"type",      "format",   "description",     "nullable",
                                     "enum",      "required", "minItems",        "maxItems",
                                     "minimum",   "maximum",  "title",           "minLength",
                                     "maxLength", "pattern",  "propertyOrdering"};
    QJsonObject out;
    for (auto it = in.begin(); it != in.end(); ++it) {
        const QString k = it.key();
        if (k == QLatin1String("properties")) {
            QJsonObject props;
            const QJsonObject p = it.value().toObject();
            for (auto pi = p.begin(); pi != p.end(); ++pi)
                props.insert(pi.key(), schema(pi.value().toObject()));
            out.insert(k, props);
        } else if (k == QLatin1String("items")) {
            out.insert(k, schema(it.value().toObject()));
        } else if (k == QLatin1String("anyOf") || k == QLatin1String("oneOf")) {
            QJsonArray any;
            for (const auto &v : it.value().toArray())
                any.append(schema(v.toObject()));
            out.insert(QStringLiteral("anyOf"), any);
        } else if (k == QLatin1String("type") && it.value().isArray()) {
            // ["string", "null"]: the type, nullable.
            QString type;
            for (const auto &v : it.value().toArray())
                if (v.toString() == QLatin1String("null"))
                    out.insert("nullable", true);
                else if (type.isEmpty())
                    type = v.toString();
            if (!type.isEmpty())
                out.insert(k, type);
        } else if (keep.contains(k)) {
            out.insert(k, it.value());
        }
    }
    // Required names must exist as properties.
    if (out.contains("required")) {
        const QJsonObject props = out.value("properties").toObject();
        QJsonArray req;
        for (const auto &r : out.value("required").toArray())
            if (props.contains(r.toString()))
                req.append(r);
        if (req.isEmpty())
            out.remove("required");
        else
            out.insert("required", req);
    }
    return out;
}

QJsonObject buildBody(const ChatRequest &request, const ModelInfo &model)
{
    QJsonArray contents;
    QHash<QString, QString> callNames; // tool_use id → function name (functionResponse needs it)
    for (const auto &v : request.messages) {
        const QJsonObject m = v.toObject();
        const bool assistant = m.value("role").toString() == QLatin1String("assistant");
        QJsonArray parts;
        const QJsonValue content = m.value("content");
        if (content.isString()) {
            parts.append(QJsonObject{{"text", content.toString()}});
        } else {
            QJsonArray responses;
            for (const auto &b : content.toArray()) {
                const QJsonObject o = b.toObject();
                const QString type = o.value("type").toString();
                QJsonObject part;
                if (type == QLatin1String("text")) {
                    part.insert("text", o.value("text").toString());
                } else if (type == QLatin1String("image") && !assistant) {
                    const QJsonObject src = o.value("source").toObject();
                    part.insert("inlineData", QJsonObject{{"mimeType", src.value("media_type")},
                                                          {"data", src.value("data")}});
                } else if (type == QLatin1String("tool_use") && assistant) {
                    callNames.insert(o.value("id").toString(), o.value("name").toString());
                    part.insert("functionCall", QJsonObject{{"name", o.value("name")},
                                                            {"args", o.value("input").toObject()}});
                } else if (type == QLatin1String("tool_result") && !assistant) {
                    const QJsonValue c = o.value("content");
                    QString text = c.toString();
                    if (c.isArray())
                        for (const auto &cb : c.toArray())
                            text += cb.toObject().value("text").toString();
                    const QString key = o.value("is_error").toBool() ? QStringLiteral("error")
                                                                     : QStringLiteral("result");
                    responses.append(QJsonObject{
                        {"functionResponse",
                         QJsonObject{{"name", callNames.value(o.value("tool_use_id").toString())},
                                     {"response", QJsonObject{{key, text}}}}}});
                    // Pictures the tool returned: after the responses, in the same turn.
                    for (const auto &cb : c.toArray()) {
                        const QJsonObject img = cb.toObject();
                        if (img.value("type").toString() != QLatin1String("image"))
                            continue;
                        const QJsonObject src = img.value("source").toObject();
                        parts.append(QJsonObject{
                            {"inlineData", QJsonObject{{"mimeType", src.value("media_type")},
                                                       {"data", src.value("data")}}}});
                    }
                    continue;
                } else {
                    continue;
                }
                if (assistant && o.contains("thoughtSignature"))
                    part.insert("thoughtSignature", o.value("thoughtSignature"));
                parts.append(part);
            }
            // Function responses answer the previous model turn and come first.
            for (qsizetype i = responses.size() - 1; i >= 0; --i)
                parts.prepend(responses[i]);
        }
        if (parts.isEmpty())
            continue;
        contents.append(QJsonObject{{"role", assistant ? "model" : "user"}, {"parts", parts}});
    }
    QJsonObject body{{"contents", contents}};
    if (!request.tools.isEmpty()) {
        QJsonArray decls;
        for (const ToolSpec &t : request.tools)
            decls.append(QJsonObject{{"name", t.name},
                                     {"description", t.description},
                                     {"parameters", schema(t.inputSchema)}});
        body.insert("tools", QJsonArray{QJsonObject{{"functionDeclarations", decls}}});
    }
    if (!request.system.isEmpty())
        body.insert("systemInstruction",
                    QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", request.system}}}}});
    QJsonObject config;
    QJsonObject thinking;
    if (model.thinking != ThinkingMode::None && request.showThinking)
        thinking.insert("includeThoughts", true);
    // The effort as Gemini's thinking level (it has low, medium and high).
    if (model.supportsEffort && !request.effort.isEmpty() && request.effort != QLatin1String("off"))
        thinking.insert("thinkingLevel", request.effort == QLatin1String("low") ||
                                                 request.effort == QLatin1String("medium")
                                             ? request.effort
                                             : QStringLiteral("high"));
    if (!thinking.isEmpty())
        config.insert("thinkingConfig", thinking);
    if (!config.isEmpty())
        body.insert("generationConfig", config);
    return body;
}

// --- Decoder -----------------------------------------------------------------

void Decoder::openBlock(const QString &kind, QList<AgentEvent> &out)
{
    if (m_openKind == kind)
        return;
    closeBlock(out);
    m_openKind = kind;
    AgentEvent e;
    e.type = AgentEvent::Type::BlockStart;
    e.blockIndex = ++m_blockIndex;
    e.blockKind = kind;
    out.append(e);
}

void Decoder::closeBlock(QList<AgentEvent> &out)
{
    if (m_openKind.isEmpty())
        return;
    AgentEvent e;
    e.type = AgentEvent::Type::BlockStop;
    e.blockIndex = m_blockIndex;
    out.append(e);
    m_openKind.clear();
}

QList<AgentEvent> Decoder::consume(const SseEvent &sse)
{
    QList<AgentEvent> out;
    if (m_finished)
        return out;
    const QJsonObject chunk = QJsonDocument::fromJson(sse.data).object();
    if (chunk.isEmpty())
        return out;

    if (chunk.contains("error")) {
        const QJsonObject err = chunk.value("error").toObject();
        AgentEvent e;
        e.type = AgentEvent::Type::Error;
        e.errorType = err.value("status").toString(QStringLiteral("api_error"));
        e.text = err.value("message").toString();
        e.retryable = !m_sawContent && (e.errorType == QLatin1String("UNAVAILABLE") ||
                                        e.errorType == QLatin1String("RESOURCE_EXHAUSTED"));
        out.append(e);
        return out;
    }

    if (!m_started) {
        m_started = true;
        AgentEvent e;
        e.type = AgentEvent::Type::MessageStart;
        e.messageId = chunk.value("responseId").toString();
        e.model = chunk.value("modelVersion").toString();
        out.append(e);
    }

    const QString blocked =
        chunk.value("promptFeedback").toObject().value("blockReason").toString();
    if (!blocked.isEmpty()) {
        m_sawFinish = true;
        m_stopReason = QStringLiteral("refusal");
    }

    const QJsonArray candidates = chunk.value("candidates").toArray();
    if (!candidates.isEmpty()) {
        const QJsonObject cand = candidates.first().toObject();
        for (const auto &pv : cand.value("content").toObject().value("parts").toArray()) {
            const QJsonObject part = pv.toObject();
            if (part.contains("thoughtSignature") && !part.value("thought").toBool() &&
                !part.contains("functionCall"))
                m_signature = part.value("thoughtSignature").toString();
            if (part.contains("functionCall")) {
                m_sawFunctionCall = true;
                m_sawContent = true;
                const QJsonObject fc = part.value("functionCall").toObject();
                QJsonObject block{
                    {"type", "tool_use"},
                    {"id", fc.value("id").toString(
                               QStringLiteral("gemini_call_%1").arg(m_calls.size() + 1))},
                    {"name", fc.value("name")},
                    {"input", fc.value("args").toObject()}};
                if (part.contains("thoughtSignature"))
                    block.insert("thoughtSignature", part.value("thoughtSignature"));
                m_calls.append(block);
                closeBlock(out);
                AgentEvent e;
                e.type = AgentEvent::Type::BlockStart;
                e.blockIndex = ++m_blockIndex;
                e.blockKind = QStringLiteral("tool_use");
                e.toolName = fc.value("name").toString();
                out.append(e);
                AgentEvent stop;
                stop.type = AgentEvent::Type::BlockStop;
                stop.blockIndex = m_blockIndex;
                out.append(stop);
                continue;
            }
            const QString text = part.value("text").toString();
            if (text.isEmpty())
                continue;
            const bool thought = part.value("thought").toBool();
            openBlock(thought ? QStringLiteral("thinking") : QStringLiteral("text"), out);
            m_sawContent = true;
            (thought ? m_thinking : m_text) += text;
            AgentEvent e;
            e.type = thought ? AgentEvent::Type::ThinkingDelta : AgentEvent::Type::TextDelta;
            e.blockIndex = m_blockIndex;
            e.text = text;
            out.append(e);
        }
        const QString fr = cand.value("finishReason").toString();
        if (!fr.isEmpty() && fr != QLatin1String("FINISH_REASON_UNSPECIFIED")) {
            m_sawFinish = true;
            m_stopReason = m_sawFunctionCall ? QStringLiteral("tool_use") : mapFinish(fr);
            closeBlock(out);
        }
    }

    const QJsonObject um = chunk.value("usageMetadata").toObject();
    if (!um.isEmpty()) {
        const qint64 cached = um.value("cachedContentTokenCount").toInteger();
        m_usage.cacheReadTokens = cached;
        m_usage.inputTokens = um.value("promptTokenCount").toInteger() - cached;
        m_usage.outputTokens = um.value("candidatesTokenCount").toInteger() +
                               um.value("thoughtsTokenCount").toInteger();
        AgentEvent e;
        e.type = AgentEvent::Type::UsageUpdate;
        e.usage = m_usage;
        out.append(e);
    }
    return out;
}

QList<AgentEvent> Decoder::streamEnded()
{
    QList<AgentEvent> out;
    if (m_finished || !m_sawFinish)
        return out; // no finishReason: the response was cut off
    closeBlock(out);
    m_finished = true;
    AgentEvent e;
    e.type = AgentEvent::Type::MessageStop;
    e.stopReason = m_stopReason;
    e.usage = m_usage;
    out.append(e);
    return out;
}

QJsonArray Decoder::assistantContent() const
{
    QJsonArray out;
    if (!m_thinking.isEmpty())
        out.append(QJsonObject{{"type", "thinking"}, {"thinking", m_thinking}});
    if (!m_text.isEmpty()) {
        QJsonObject t{{"type", "text"}, {"text", m_text}};
        if (!m_signature.isEmpty())
            t.insert("thoughtSignature", m_signature);
        out.append(t);
    }
    for (const QJsonObject &c : m_calls)
        out.append(c);
    return out;
}

// --- Provider ----------------------------------------------------------------

Provider::Provider(QNetworkAccessManager *nam, QString baseUrl)
    : m_nam(nam), m_baseUrl(std::move(baseUrl))
{
}

QString Provider::base() const
{
    QString b = m_baseUrl.isEmpty() ? QString::fromLatin1(kDefaultBaseUrl) : m_baseUrl;
    while (b.endsWith(QLatin1Char('/')))
        b.chop(1);
    return b;
}

QList<ModelInfo> Provider::models() const
{
    QList<ModelInfo> out = m_models;
    for (ModelInfo &m : out) {
        if (m.thinking == ThinkingMode::None || m.supportsEffort ||
            (m_effort && m_effort->rejected(id() + QLatin1Char('/') + m.id)))
            continue;
        m.supportsEffort = true;
        m.effortLevels = {QStringLiteral("low"), QStringLiteral("medium"), QStringLiteral("high")};
    }
    return out;
}

ProviderStream *Provider::stream(const ChatRequest &chat, QObject *parent)
{
    ModelInfo info;
    info.id = chat.model;
    for (const ModelInfo &m : models())
        if (m.id == chat.model)
            info = m;
    auto make = [this, chat, info](bool withEffort, QObject *owner) -> ProviderStream * {
        ModelInfo m = info;
        m.supportsEffort = m.supportsEffort && withEffort;
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("alt"), QStringLiteral("sse"));
        const QNetworkRequest req = request(
            base(), QStringLiteral("/v1beta/models/%1:streamGenerateContent").arg(chat.model),
            m_apiKey, q);
        auto *s = new SseStream(
            m_nam, req, QJsonDocument(buildBody(chat, m)).toJson(QJsonDocument::Compact),
            [] { return std::make_unique<Decoder>(); }, m_options, owner);
        QTimer::singleShot(0, s, &SseStream::start); // let the caller connect signals first
        return s;
    };
    if (!info.supportsEffort || chat.effort.isEmpty() || chat.effort == QLatin1String("off"))
        return make(false, parent);
    const QString key = id() + QLatin1Char('/') + info.id;
    std::shared_ptr<EffortMemory> memory = m_effort;
    return new EffortRetryStream(
        make, QStringLiteral("thinking"),
        [memory, key] {
            if (memory)
                memory->reject(key);
        },
        parent);
}

void Provider::testConnection(std::function<void(bool, QString)> done)
{
    QNetworkRequest req = request(base(), QStringLiteral("/v1beta/models"), m_apiKey);
    req.setTransferTimeout(15000);
    QNetworkReply *reply = m_nam->get(req);
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, done] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 200) {
            done(true, QObject::tr("Connected"));
            return;
        }
        done(false, status > 0 ? SseStream::parseHttpError(status, reply->readAll()).second
                               : reply->errorString());
    });
}

} // namespace skyrix::gemini
