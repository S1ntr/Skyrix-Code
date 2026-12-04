#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>

#include "agent/AgentEvent.h"
#include "providers/SseParser.h"
#include "providers/SseStream.h"

namespace skyrix::anthropic {

// Turns Messages API SSE events into Skyrix AgentEvents and reassembles the
// assistant message content exactly as it must be resent: thinking blocks keep
// their signature even when their text is empty, unknown block types are kept
// raw, tool inputs are the accumulated JSON.
class Decoder : public StreamDecoder {
public:
    QList<AgentEvent> consume(const SseEvent &sse) override;

    bool finished() const override { return m_finished; }
    bool failed() const { return m_failed; }
    bool sawContent() const override { return m_sawContent; }
    QString stopReason() const override { return m_stopReason; }
    Usage usage() const { return m_usage; }
    QString messageId() const { return m_messageId; }

    // Completed content blocks in index order, ready to append as the assistant turn.
    // Only meaningful when finished() — a cancelled/failed turn is not resent.
    QJsonArray assistantContent() const override;

private:
    struct Block {
        QJsonObject raw;     // block as started, then completed with accumulated fields
        QString text;        // text / thinking accumulator
        QString signature;
        QByteArray inputJson;
        bool stopped = false;
    };

    void applyUsage(const QJsonObject &u);

    QMap<int, Block> m_blocks;
    QString m_messageId;
    QString m_model;
    QString m_stopReason;
    Usage m_usage;
    bool m_finished = false;
    bool m_failed = false;
    bool m_sawContent = false;
};

} // namespace skyrix::anthropic
