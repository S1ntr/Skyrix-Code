#include "providers/openai/Responses.h"

#include <QJsonDocument>
#include <QTimer>

namespace skyrix::openai {

namespace {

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

QString compact(const QJsonObject &o)
{
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

} // namespace

QJsonObject buildResponsesBody(const ChatRequest &request, const ModelInfo &model)
{
    QJsonArray input;
    for (const auto &v : request.messages) {
        const QJsonObject m = v.toObject();
        const QString role = m.value("role").toString();
        const QJsonValue content = m.value("content");
        if (content.isString()) {
            if (!content.toString().isEmpty())
                input.append(QJsonObject{{"role", role}, {"content", content}});
            continue;
        }
        const QJsonArray blocks = content.toArray();
        if (role == QLatin1String("assistant")) {
            // Items in the order they were produced: reasoning stays next to its calls.
            QString text;
            auto flushText = [&] {
                if (!text.isEmpty())
                    input.append(QJsonObject{{"role", "assistant"}, {"content", text}});
                text.clear();
            };
            for (const auto &b : blocks) {
                const QJsonObject o = b.toObject();
                const QString type = o.value("type").toString();
                if (type == QLatin1String("text")) {
                    if (!text.isEmpty())
                        text += QStringLiteral("\n\n");
                    text += o.value("text").toString();
                } else if (type == QLatin1String("openai_reasoning")) {
                    flushText();
                    input.append(o.value("item").toObject());
                } else if (type == QLatin1String("tool_use")) {
                    flushText();
                    input.append(QJsonObject{{"type", "function_call"},
                                             {"call_id", o.value("id")},
                                             {"name", o.value("name")},
                                             {"arguments", compact(o.value("input").toObject())}});
                } // thinking without an item (Chat Completions era) is not resent
            }
            flushText();
            continue;
        }
        // User turn: tool results first (they answer the previous assistant turn). Pictures a
        // tool returned go in the user message after them.
        QJsonArray parts;
        QJsonArray toolPictures;
        auto picture = [](const QJsonObject &o) {
            const QJsonObject src = o.value("source").toObject();
            return QJsonObject{{"type", "input_image"},
                               {"image_url", QStringLiteral("data:%1;base64,%2")
                                                 .arg(src.value("media_type").toString(),
                                                      src.value("data").toString())}};
        };
        for (const auto &b : blocks) {
            const QJsonObject o = b.toObject();
            const QString type = o.value("type").toString();
            if (type == QLatin1String("tool_result")) {
                input.append(QJsonObject{{"type", "function_call_output"},
                                         {"call_id", o.value("tool_use_id")},
                                         {"output", textOf(o.value("content"))}});
                for (const auto &c : o.value("content").toArray())
                    if (c.toObject().value("type").toString() == QLatin1String("image"))
                        toolPictures.append(picture(c.toObject()));
            } else if (type == QLatin1String("text") && !o.value("text").toString().isEmpty()) {
                parts.append(QJsonObject{{"type", "input_text"}, {"text", o.value("text")}});
            } else if (type == QLatin1String("image")) {
                parts.append(picture(o));
            }
        }
        if (!toolPictures.isEmpty()) {
            QJsonArray all{QJsonObject{{"type", "input_text"},
                                       {"text", "Pictures the tools above returned:"}}};
            for (const auto &p : toolPictures)
                all.append(p);
            for (const auto &p : parts)
                all.append(p);
            parts = all;
        }
        if (!parts.isEmpty())
            input.append(QJsonObject{{"role", "user"}, {"content", parts}});
    }

    QJsonObject body{
        {"model", request.model}, {"input", input}, {"stream", true}, {"store", false}};
    if (!request.system.isEmpty())
        body.insert("instructions", request.system);
    if (!request.tools.isEmpty()) {
        QJsonArray tools;
        for (const ToolSpec &t : request.tools)
            tools.append(QJsonObject{{"type", "function"},
                                     {"name", t.name},
                                     {"description", t.description},
                                     {"parameters", t.inputSchema},
                                     {"strict", false}}); // our schemas have optional fields
        body.insert("tools", tools);
    }
    if (model.maxOutputTokens > 0)
        body.insert("max_output_tokens", qMin(request.maxTokens, model.maxOutputTokens));
    if (model.supportsEffort && request.effort != QLatin1String("off")) {
        QString effort = request.effort;
        if (!model.effortLevels.isEmpty() && !model.effortLevels.contains(effort))
            effort = model.effortLevels.contains(QStringLiteral("high"))
                         ? QStringLiteral("high")
                         : model.effortLevels.value(0);
        QJsonObject reasoning{{"effort", effort}};
        if (request.showThinking)
            reasoning.insert("summary", QStringLiteral("auto"));
        body.insert("reasoning", reasoning);
        // Stateless requests return it anyway; asked for explicitly where reasoning is known.
        body.insert("include", QJsonArray{QStringLiteral("reasoning.encrypted_content")});
    }
    return body;
}

// --- Decoder -----------------------------------------------------------------

void ResponsesDecoder::openBlock(int index, const QString &kind, QList<AgentEvent> &out,
                                 const QString &toolName)
{
    if (m_openItem == index && m_openKind == kind)
        return;
    closeBlock(out);
    m_openItem = index;
    m_openKind = kind;
    m_items[index].block = ++m_blockIndex;
    AgentEvent e;
    e.type = AgentEvent::Type::BlockStart;
    e.blockIndex = m_blockIndex;
    e.blockKind = kind;
    e.toolName = toolName;
    out.append(e);
}

void ResponsesDecoder::closeBlock(QList<AgentEvent> &out)
{
    if (m_openItem < 0)
        return;
    AgentEvent e;
    e.type = AgentEvent::Type::BlockStop;
    e.blockIndex = m_blockIndex;
    out.append(e);
    m_openItem = -1;
    m_openKind.clear();
}

AgentEvent ResponsesDecoder::error(const QString &code, const QString &message) const
{
    AgentEvent e;
    e.type = AgentEvent::Type::Error;
    // The UI's error types (see SseStream::parseHttpError).
    if (code == QLatin1String("rate_limit_exceeded"))
        e.errorType = QStringLiteral("rate_limit_error");
    else if (code == QLatin1String("server_error") || code == QLatin1String("server_is_overloaded"))
        e.errorType = QStringLiteral("overloaded_error");
    else
        e.errorType = code.isEmpty() ? QStringLiteral("api_error") : code;
    e.text = message.isEmpty() ? QObject::tr("The response failed") : message;
    // Only transient failures are worth sending again (nothing shown yet).
    e.retryable = !m_sawContent && (code == QLatin1String("rate_limit_exceeded") ||
                                    code == QLatin1String("server_error") ||
                                    code == QLatin1String("server_is_overloaded"));
    return e;
}

void ResponsesDecoder::finish(const QJsonObject &response, const QString &stop,
                              QList<AgentEvent> &out)
{
    closeBlock(out);
    const QJsonObject usage = response.value("usage").toObject();
    if (!usage.isEmpty()) {
        // input_tokens includes the cached part.
        const qint64 cached =
            usage.value("input_tokens_details").toObject().value("cached_tokens").toInteger();
        m_usage.cacheReadTokens = cached;
        m_usage.inputTokens = usage.value("input_tokens").toInteger() - cached;
        m_usage.outputTokens = usage.value("output_tokens").toInteger();
        AgentEvent u;
        u.type = AgentEvent::Type::UsageUpdate;
        u.usage = m_usage;
        out.append(u);
    }
    bool calls = false;
    for (const Item &it : std::as_const(m_items))
        calls = calls || it.kind == QLatin1String("function_call");
    m_stopReason = calls && stop == QLatin1String("end_turn") ? QStringLiteral("tool_use") : stop;
    m_finished = true;
    AgentEvent e;
    e.type = AgentEvent::Type::MessageStop;
    e.stopReason = m_stopReason;
    e.usage = m_usage;
    out.append(e);
}

QList<AgentEvent> ResponsesDecoder::consume(const SseEvent &sse)
{
    QList<AgentEvent> out;
    if (m_finished)
        return out;
    const QJsonObject ev = QJsonDocument::fromJson(sse.data).object();
    if (ev.isEmpty())
        return out;
    QString type = ev.value("type").toString();
    if (type.isEmpty())
        type = sse.event;

    if (type == QLatin1String("error")) {
        closeBlock(out);
        out.append(error(ev.value("code").toString(), ev.value("message").toString()));
        return out;
    }
    if (type == QLatin1String("response.failed")) {
        const QJsonObject err = ev.value("response").toObject().value("error").toObject();
        closeBlock(out);
        out.append(error(err.value("code").toString(), err.value("message").toString()));
        return out;
    }

    if (!m_started) {
        m_started = true;
        const QJsonObject r = ev.value("response").toObject();
        AgentEvent e;
        e.type = AgentEvent::Type::MessageStart;
        e.messageId = r.value("id").toString();
        e.model = r.value("model").toString();
        out.append(e);
    }

    const int index = ev.value("output_index").toInt(-1);
    if (type == QLatin1String("response.output_item.added")) {
        const QJsonObject item = ev.value("item").toObject();
        Item &it = m_items[index];
        it.kind = item.value("type").toString();
        if (it.kind == QLatin1String("function_call")) {
            it.callId = item.value("call_id").toString();
            it.name = item.value("name").toString();
            it.arguments = item.value("arguments").toString();
            m_sawContent = true;
            openBlock(index, QStringLiteral("tool_use"), out, it.name);
        }
    } else if (type == QLatin1String("response.output_text.delta") ||
               type == QLatin1String("response.refusal.delta")) {
        const QString delta = ev.value("delta").toString();
        if (!delta.isEmpty()) {
            if (m_items[index].kind.isEmpty())
                m_items[index].kind = QStringLiteral("message");
            openBlock(index, QStringLiteral("text"), out);
            m_items[index].text += delta;
            m_sawContent = true;
            AgentEvent e;
            e.type = AgentEvent::Type::TextDelta;
            e.blockIndex = m_blockIndex;
            e.text = delta;
            out.append(e);
        }
    } else if (type == QLatin1String("response.reasoning_summary_text.delta")) {
        QString delta = ev.value("delta").toString();
        if (!delta.isEmpty()) {
            Item &it = m_items[index];
            // A new summary part starts a new paragraph of the same thinking block.
            const int part = ev.value("summary_index").toInt();
            if (part != it.summaryPart && !it.text.isEmpty())
                delta.prepend(QStringLiteral("\n\n"));
            it.summaryPart = part;
            if (it.kind.isEmpty())
                it.kind = QStringLiteral("reasoning");
            openBlock(index, QStringLiteral("thinking"), out);
            it.text += delta;
            m_sawContent = true;
            AgentEvent e;
            e.type = AgentEvent::Type::ThinkingDelta;
            e.blockIndex = m_blockIndex;
            e.text = std::move(delta);
            out.append(e);
        }
    } else if (type == QLatin1String("response.function_call_arguments.delta")) {
        m_items[index].arguments += ev.value("delta").toString();
    } else if (type == QLatin1String("response.function_call_arguments.done")) {
        m_items[index].arguments = ev.value("arguments").toString();
    } else if (type == QLatin1String("response.output_item.done")) {
        const QJsonObject item = ev.value("item").toObject();
        Item &it = m_items[index];
        if (it.kind.isEmpty())
            it.kind = item.value("type").toString();
        it.done = item;
        if (it.kind == QLatin1String("function_call")) {
            if (item.contains("arguments"))
                it.arguments = item.value("arguments").toString();
            if (it.callId.isEmpty())
                it.callId = item.value("call_id").toString();
            if (it.name.isEmpty())
                it.name = item.value("name").toString();
        } else if (it.kind == QLatin1String("message") && it.text.isEmpty()) {
            for (const auto &c : item.value("content").toArray())
                it.text += c.toObject().value("text").toString();
        }
        if (m_openItem == index)
            closeBlock(out);
    } else if (type == QLatin1String("response.completed")) {
        finish(ev.value("response").toObject(), QStringLiteral("end_turn"), out);
    } else if (type == QLatin1String("response.incomplete")) {
        const QJsonObject r = ev.value("response").toObject();
        const QString reason = r.value("incomplete_details").toObject().value("reason").toString();
        finish(r,
               reason == QLatin1String("content_filter") ? QStringLiteral("refusal")
                                                         : QStringLiteral("max_tokens"),
               out);
    }
    return out;
}

QJsonArray ResponsesDecoder::assistantContent() const
{
    QJsonArray out;
    int n = 0;
    for (const Item &it : m_items) {
        if (it.kind == QLatin1String("reasoning")) {
            if (!it.text.isEmpty())
                out.append(QJsonObject{{"type", "thinking"}, {"thinking", it.text}});
            // Stateless requests can only refer back to reasoning through its encrypted content.
            if (it.done.contains("encrypted_content"))
                out.append(QJsonObject{{"type", "openai_reasoning"}, {"item", it.done}});
        } else if (it.kind == QLatin1String("message")) {
            if (!it.text.isEmpty())
                out.append(QJsonObject{{"type", "text"}, {"text", it.text}});
        } else if (it.kind == QLatin1String("function_call")) {
            ++n;
            const QJsonDocument args = QJsonDocument::fromJson(
                it.arguments.isEmpty() ? QByteArray("{}") : it.arguments.toUtf8());
            out.append(QJsonObject{
                {"type", "tool_use"},
                {"id", it.callId.isEmpty() ? QStringLiteral("call_%1").arg(n) : it.callId},
                {"name", it.name},
                {"input", args.isObject() ? args.object() : QJsonObject()}});
        }
    }
    return out;
}

// --- Provider ----------------------------------------------------------------

QList<ModelInfo> ResponsesProvider::models() const
{
    QList<ModelInfo> out = m_models;
    for (ModelInfo &m : out) {
        if (m.supportsEffort || (m_effort && m_effort->rejected(id() + QLatin1Char('/') + m.id)))
            continue;
        m.supportsEffort = true;
        if (m.effortLevels.isEmpty())
            m.effortLevels = {QStringLiteral("low"), QStringLiteral("medium"),
                              QStringLiteral("high")};
    }
    return out;
}

ProviderStream *ResponsesProvider::stream(const ChatRequest &request, QObject *parent)
{
    ModelInfo model;
    for (const ModelInfo &m : models())
        if (m.id == request.model)
            model = m;
    auto make = [this, request, model](bool withEffort, QObject *owner) -> ProviderStream * {
        ModelInfo m = model;
        m.supportsEffort = m.supportsEffort && withEffort;
        const QJsonObject body = buildResponsesBody(request, m);
        QNetworkRequest req =
            authorizedRequest(m_spec, QStringLiteral("/v1/responses"), m_apiKey, {}, m_baseUrl);
        auto *s = new SseStream(
            m_nam, req, QJsonDocument(body).toJson(QJsonDocument::Compact),
            [] { return std::make_unique<ResponsesDecoder>(); }, m_options, owner);
        QTimer::singleShot(0, s, &SseStream::start); // let the caller connect signals first
        return s;
    };
    if (!model.supportsEffort || request.effort.isEmpty() || request.effort == QLatin1String("off"))
        return make(false, parent);
    const QString key = id() + QLatin1Char('/') + model.id;
    std::shared_ptr<EffortMemory> memory = m_effort;
    return new EffortRetryStream(
        make, QStringLiteral("reasoning"),
        [memory, key] {
            if (memory)
                memory->reject(key);
        },
        parent);
}

} // namespace skyrix::openai
