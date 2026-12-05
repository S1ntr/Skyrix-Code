#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QMap>

#include "providers/EffortRetry.h"
#include "providers/openai/ChatCompletions.h"

namespace skyrix::openai {

// OpenAI's own API speaks the Responses API (POST /v1/responses); every other
// OpenAI-compatible source stays on Chat Completions.
//
// Stored assistant turns use Skyrix blocks in output order: thinking (the reasoning
// summary, shown in the transcript), {type: "openai_reasoning", item} (the reasoning
// item as received, with its encrypted content, resent so the model keeps its
// reasoning between tool calls; ignored by the transcript and dropped for other
// providers), text and tool_use (id = the call_id).

// Body for POST /v1/responses. Stateless (store: false): the whole history is sent.
// `reasoning` only goes out where the model's metadata says it takes an effort, and
// max_output_tokens only where its limit is known (a guess past it is rejected).
QJsonObject buildResponsesBody(const ChatRequest &request, const ModelInfo &model);

// Decodes Responses API stream events (the type is inside each data object; the
// stream has no [DONE] line: response.completed / .incomplete end it).
class ResponsesDecoder : public StreamDecoder {
public:
    QList<AgentEvent> consume(const SseEvent &sse) override;
    bool finished() const override { return m_finished; }
    bool sawContent() const override { return m_sawContent; }
    QString stopReason() const override { return m_stopReason; }
    QJsonArray assistantContent() const override;
    Usage usage() const { return m_usage; }

private:
    struct Item {
        QString kind;     // message | reasoning | function_call
        QString text;     // message text, or the reasoning summary
        QJsonObject done; // the item from response.output_item.done
        QString callId;
        QString name;
        QString arguments;
        int summaryPart = 0; // summary_index of the last reasoning delta
        int block = -1;      // the Skyrix block of this item
    };
    void openBlock(int index, const QString &kind, QList<AgentEvent> &out,
                   const QString &toolName = {});
    void closeBlock(QList<AgentEvent> &out);
    void finish(const QJsonObject &response, const QString &stop, QList<AgentEvent> &out);
    AgentEvent error(const QString &code, const QString &message) const;

    bool m_started = false;
    bool m_finished = false;
    bool m_sawContent = false;
    QString m_stopReason;
    Usage m_usage;
    QMap<int, Item> m_items; // by output_index, i.e. in output order
    int m_blockIndex = -1;
    int m_openItem = -1; // output_index whose block is open
    QString m_openKind;
};

// OpenAI's model list says nothing about reasoning: every model is offered an effort, and
// one whose API refuses it is remembered without (EffortRetryStream).
class ResponsesProvider : public CompatProvider {
public:
    using CompatProvider::CompatProvider;
    QList<ModelInfo> models() const override;
    ProviderStream *stream(const ChatRequest &request, QObject *parent) override;
    void setEffortMemory(std::shared_ptr<EffortMemory> m) { m_effort = std::move(m); }

private:
    std::shared_ptr<EffortMemory> m_effort;
};

} // namespace skyrix::openai
