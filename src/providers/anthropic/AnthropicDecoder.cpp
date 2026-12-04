#include "providers/anthropic/AnthropicDecoder.h"

#include <QJsonDocument>
#include <QJsonParseError>

namespace skyrix::anthropic {

namespace {
bool isRetryableError(const QString &type)
{
    return type == "overloaded_error" || type == "rate_limit_error" || type == "api_error";
}
} // namespace

void Decoder::applyUsage(const QJsonObject &u)
{
    // message_start carries input-side counts; message_delta carries cumulative output.
    if (u.contains("input_tokens"))
        m_usage.inputTokens = u.value("input_tokens").toInteger();
    if (u.contains("output_tokens"))
        m_usage.outputTokens = u.value("output_tokens").toInteger();
    if (u.contains("cache_read_input_tokens"))
        m_usage.cacheReadTokens = u.value("cache_read_input_tokens").toInteger();
    if (u.contains("cache_creation_input_tokens"))
        m_usage.cacheWriteTokens = u.value("cache_creation_input_tokens").toInteger();
}

QList<AgentEvent> Decoder::consume(const SseEvent &sse)
{
    QList<AgentEvent> out;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(sse.data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return out; // tolerate garbage / keep-alives
    const QJsonObject obj = doc.object();
    const QString type = obj.value("type").toString(sse.event);

    if (type == "ping")
        return out;

    if (type == "message_start") {
        const QJsonObject msg = obj.value("message").toObject();
        m_messageId = msg.value("id").toString();
        m_model = msg.value("model").toString();
        applyUsage(msg.value("usage").toObject());
        AgentEvent e;
        e.type = AgentEvent::Type::MessageStart;
        e.messageId = m_messageId;
        e.model = m_model;
        out.append(e);
        AgentEvent u;
        u.type = AgentEvent::Type::UsageUpdate;
        u.messageId = m_messageId;
        u.usage = m_usage;
        out.append(u);
        return out;
    }

    if (type == "content_block_start") {
        m_sawContent = true;
        const int index = obj.value("index").toInt();
        Block b;
        b.raw = obj.value("content_block").toObject();
        const QString kind = b.raw.value("type").toString();
        if (kind == "text")
            b.text = b.raw.value("text").toString();
        else if (kind == "thinking") {
            b.text = b.raw.value("thinking").toString();
            b.signature = b.raw.value("signature").toString();
        }
        m_blocks.insert(index, b);

        AgentEvent e;
        e.type = AgentEvent::Type::BlockStart;
        e.messageId = m_messageId;
        e.blockIndex = index;
        e.blockKind = kind;
        if (kind == "tool_use") {
            e.toolId = b.raw.value("id").toString();
            e.toolName = b.raw.value("name").toString();
        }
        out.append(e);
        return out;
    }

    if (type == "content_block_delta") {
        const int index = obj.value("index").toInt();
        auto it = m_blocks.find(index);
        if (it == m_blocks.end())
            return out;
        const QJsonObject delta = obj.value("delta").toObject();
        const QString dt = delta.value("type").toString();
        AgentEvent e;
        e.messageId = m_messageId;
        e.blockIndex = index;
        if (dt == "text_delta") {
            const QString t = delta.value("text").toString();
            it->text += t;
            e.type = AgentEvent::Type::TextDelta;
            e.text = t;
            out.append(e);
        } else if (dt == "thinking_delta") {
            const QString t = delta.value("thinking").toString();
            it->text += t;
            e.type = AgentEvent::Type::ThinkingDelta;
            e.text = t;
            out.append(e);
        } else if (dt == "signature_delta") {
            it->signature += delta.value("signature").toString();
        } else if (dt == "input_json_delta") {
            const QString frag = delta.value("partial_json").toString();
            it->inputJson += frag.toUtf8();
            e.type = AgentEvent::Type::ToolInputDelta;
            e.toolId = it->raw.value("id").toString();
            e.text = frag;
            out.append(e);
        }
        // Unknown delta types are ignored; the block stays resendable as started.
        return out;
    }

    if (type == "content_block_stop") {
        const int index = obj.value("index").toInt();
        auto it = m_blocks.find(index);
        if (it == m_blocks.end())
            return out;
        it->stopped = true;
        const QString kind = it->raw.value("type").toString();
        AgentEvent e;
        e.type = AgentEvent::Type::BlockStop;
        e.messageId = m_messageId;
        e.blockIndex = index;
        e.blockKind = kind;
        if (kind == "text") {
            it->raw.insert("text", it->text);
        } else if (kind == "thinking") {
            it->raw.insert("thinking", it->text);
            it->raw.insert("signature", it->signature);
        } else if (kind == "tool_use") {
            QJsonObject input;
            bool valid = true;
            if (!it->inputJson.trimmed().isEmpty()) {
                QJsonParseError perr{};
                const QJsonDocument idoc = QJsonDocument::fromJson(it->inputJson, &perr);
                valid = perr.error == QJsonParseError::NoError && idoc.isObject();
                if (valid)
                    input = idoc.object();
            }
            it->raw.insert("input", input);
            e.toolId = it->raw.value("id").toString();
            e.toolName = it->raw.value("name").toString();
            e.input = input;
            e.inputValid = valid;
        }
        out.append(e);
        return out;
    }

    if (type == "message_delta") {
        const QJsonObject delta = obj.value("delta").toObject();
        if (delta.contains("stop_reason") && !delta.value("stop_reason").isNull())
            m_stopReason = delta.value("stop_reason").toString();
        applyUsage(obj.value("usage").toObject());
        AgentEvent u;
        u.type = AgentEvent::Type::UsageUpdate;
        u.messageId = m_messageId;
        u.usage = m_usage;
        out.append(u);
        return out;
    }

    if (type == "message_stop") {
        m_finished = true;
        AgentEvent e;
        e.type = AgentEvent::Type::MessageStop;
        e.messageId = m_messageId;
        e.stopReason = m_stopReason;
        e.usage = m_usage;
        out.append(e);
        return out;
    }

    if (type == "error") {
        m_failed = true;
        const QJsonObject error = obj.value("error").toObject();
        AgentEvent e;
        e.type = AgentEvent::Type::Error;
        e.messageId = m_messageId;
        e.errorType = error.value("type").toString();
        e.text = error.value("message").toString();
        // Retrying is only safe before any content was produced.
        e.retryable = isRetryableError(e.errorType) && !m_sawContent;
        out.append(e);
        return out;
    }

    return out; // unknown event types are ignored
}

QJsonArray Decoder::assistantContent() const
{
    QJsonArray content;
    for (auto it = m_blocks.cbegin(); it != m_blocks.cend(); ++it) {
        if (!it->stopped)
            continue; // incomplete block (cancel / failure) is never resent
        content.append(it->raw);
    }
    return content;
}

} // namespace skyrix::anthropic
