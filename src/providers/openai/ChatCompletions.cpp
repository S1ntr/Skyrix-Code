#include "providers/openai/ChatCompletions.h"

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>

namespace skyrix::openai {

namespace {

// Concatenated text blocks of a Skyrix/Anthropic-style content value.
QString textOf(const QJsonValue &content)
{
    if (content.isString())
        return content.toString();
    QStringList parts;
    for (const auto &b : content.toArray()) {
        const QJsonObject o = b.toObject();
        if (o.value("type").toString() == QLatin1String("text"))
            parts << o.value("text").toString();
    }
    return parts.join(QStringLiteral("\n\n"));
}

QString mapFinish(const QString &reason)
{
    if (reason == QLatin1String("stop"))
        return QStringLiteral("end_turn");
    if (reason == QLatin1String("length"))
        return QStringLiteral("max_tokens");
    if (reason == QLatin1String("tool_calls") || reason == QLatin1String("function_call"))
        return QStringLiteral("tool_use");
    if (reason == QLatin1String("content_filter"))
        return QStringLiteral("refusal");
    return reason;
}

} // namespace

CompatOptions compatOptionsFor(const QString &providerId)
{
    CompatOptions o;
    o.streamUsage = providerId != QLatin1String("mistral");
    o.reasoningParam = providerId == QLatin1String("openrouter");
    return o;
}

QJsonObject buildBody(const ChatRequest &request, const CompatOptions &options)
{
    QJsonArray messages;
    if (!request.system.isEmpty())
        messages.append(QJsonObject{{"role", "system"}, {"content", request.system}});
    for (const auto &v : request.messages) {
        const QJsonObject m = v.toObject();
        const QString text = textOf(m.value("content"));
        if (text.isEmpty())
            continue;
        messages.append(QJsonObject{{"role", m.value("role").toString()}, {"content", text}});
    }
    QJsonObject body{{"model", request.model}, {"messages", messages}, {"stream", true}};
    if (options.streamUsage)
        body.insert("stream_options", QJsonObject{{"include_usage", true}});
    if (options.reasoningParam) {
        // OpenRouter normalises effort across models and ignores it where unsupported.
        const QString e =
            request.effort == QLatin1String("low") || request.effort == QLatin1String("medium")
                ? request.effort
                : QStringLiteral("high");
        body.insert("reasoning", QJsonObject{{"effort", e}});
    }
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

AgentEvent Decoder::finish()
{
    m_finished = true;
    if (m_stopReason.isEmpty())
        m_stopReason = QStringLiteral("end_turn");
    AgentEvent e;
    e.type = AgentEvent::Type::MessageStop;
    e.stopReason = m_stopReason;
    e.usage = m_usage;
    return e;
}

QList<AgentEvent> Decoder::consume(const SseEvent &sse)
{
    QList<AgentEvent> out;
    if (m_finished)
        return out;
    const QByteArray data = sse.data.trimmed();
    if (data == "[DONE]") {
        closeBlock(out);
        out.append(finish());
        return out;
    }
    const QJsonObject chunk = QJsonDocument::fromJson(data).object();
    if (chunk.isEmpty())
        return out;

    if (chunk.contains("error")) {
        const QJsonObject err = chunk.value("error").toObject();
        AgentEvent e;
        e.type = AgentEvent::Type::Error;
        e.errorType = err.value("type").toString(err.value("code").toVariant().toString());
        if (e.errorType.isEmpty())
            e.errorType = QStringLiteral("api_error");
        e.text = err.value("message").toString();
        e.retryable = !m_sawContent;
        out.append(e);
        return out;
    }

    if (!m_started) {
        m_started = true;
        AgentEvent e;
        e.type = AgentEvent::Type::MessageStart;
        e.messageId = chunk.value("id").toString();
        e.model = chunk.value("model").toString();
        out.append(e);
    }

    const QJsonArray choices = chunk.value("choices").toArray();
    if (!choices.isEmpty()) {
        const QJsonObject choice = choices.first().toObject();
        const QJsonObject delta = choice.value("delta").toObject();
        QString reasoning = delta.value("reasoning_content").toString();
        if (reasoning.isEmpty())
            reasoning = delta.value("reasoning").toString();
        if (!reasoning.isEmpty()) {
            openBlock(QStringLiteral("thinking"), out);
            m_sawContent = true;
            m_thinking += reasoning;
            AgentEvent e;
            e.type = AgentEvent::Type::ThinkingDelta;
            e.blockIndex = m_blockIndex;
            e.text = reasoning;
            out.append(e);
        }
        const QString text = delta.value("content").toString();
        if (!text.isEmpty()) {
            openBlock(QStringLiteral("text"), out);
            m_sawContent = true;
            m_text += text;
            AgentEvent e;
            e.type = AgentEvent::Type::TextDelta;
            e.blockIndex = m_blockIndex;
            e.text = text;
            out.append(e);
        }
        if (delta.contains("tool_calls"))
            m_stopReason = QStringLiteral("tool_use");
        const QJsonValue fr = choice.value("finish_reason");
        if (fr.isString() && !fr.toString().isEmpty()) {
            m_sawFinish = true;
            if (m_stopReason.isEmpty())
                m_stopReason = mapFinish(fr.toString());
            closeBlock(out);
        }
    }

    const QJsonObject usage = chunk.value("usage").toObject();
    if (!usage.isEmpty()) {
        const qint64 cached =
            usage.value("prompt_tokens_details").toObject().value("cached_tokens").toInteger();
        m_usage.cacheReadTokens = cached;
        m_usage.inputTokens = usage.value("prompt_tokens").toInteger() - cached;
        m_usage.outputTokens = usage.value("completion_tokens").toInteger();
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
        return out; // no finish_reason: the response was cut off
    closeBlock(out);
    out.append(finish());
    return out;
}

QJsonArray Decoder::assistantContent() const
{
    QJsonArray out;
    if (!m_thinking.isEmpty())
        out.append(QJsonObject{{"type", "thinking"}, {"thinking", m_thinking}});
    if (!m_text.isEmpty())
        out.append(QJsonObject{{"type", "text"}, {"text", m_text}});
    return out;
}

// --- Provider ----------------------------------------------------------------

CompatProvider::CompatProvider(QNetworkAccessManager *nam, const ProviderSpec &spec)
    : m_nam(nam), m_spec(spec), m_compat(compatOptionsFor(spec.id))
{
}

bool CompatProvider::isConfigured() const
{
    // Keyless (local) providers are usable once connected, i.e. once they have models.
    return m_spec.needsKey() ? !m_apiKey.isEmpty() : !m_models.isEmpty();
}

ProviderStream *CompatProvider::stream(const ChatRequest &request, QObject *parent)
{
    CompatOptions opts = m_compat;
    bool effort = false;
    for (const ModelInfo &m : m_models)
        if (m.id == request.model)
            effort = m.supportsEffort;
    opts.reasoningParam = opts.reasoningParam && effort; // only where the API says it is accepted
    const QJsonObject body = buildBody(request, opts);
    QNetworkRequest req = authorizedRequest(m_spec, m_spec.chatPath, m_apiKey, {}, m_baseUrl);
    auto *s = new SseStream(
        m_nam, req, QJsonDocument(body).toJson(QJsonDocument::Compact),
        [] { return std::make_unique<Decoder>(); }, m_options, parent);
    QTimer::singleShot(0, s, &SseStream::start); // let the caller connect signals first
    return s;
}

void CompatProvider::testConnection(std::function<void(bool, QString)> done)
{
    QNetworkRequest req = authorizedRequest(m_spec, m_spec.modelsPath, m_apiKey, {}, m_baseUrl);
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

} // namespace skyrix::openai
