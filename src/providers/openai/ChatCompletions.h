#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QUrl>

#include "providers/IProvider.h"
#include "providers/ProviderCatalog.h"
#include "providers/SseStream.h"

class QNetworkAccessManager;

namespace skyrix::openai {

// Options of an OpenAI-compatible Chat Completions endpoint (OpenAI, OpenRouter,
// Mistral, xAI, DeepSeek, Groq, Ollama…). Differences are data, not subclasses.
struct CompatOptions {
    bool streamUsage = true;     // stream_options.include_usage (Mistral rejects unknown fields)
    bool reasoningParam = false; // OpenRouter unified `reasoning: {effort}`
};

CompatOptions compatOptionsFor(const QString &providerId);

// Body for POST <chat path>. History messages use Skyrix block arrays
// ({role, content: [{type: "text" | "tool_use" | "tool_result" | …}]}): text is
// sent as content, tool_use as assistant tool_calls, tool_result as role "tool"
// messages; thinking is not resent.
QJsonObject buildBody(const ChatRequest &request, const CompatOptions &options);

// Decodes `data: {chunk}` lines and the final `data: [DONE]`. Reasoning deltas
// (`reasoning_content` / `reasoning`) become thinking; usage arrives in the last
// chunk. The stored turn is [{type: thinking, thinking}?, {type: text, text}].
class Decoder : public StreamDecoder {
public:
    QList<AgentEvent> consume(const SseEvent &sse) override;
    QList<AgentEvent> streamEnded() override;
    bool finished() const override { return m_finished; }
    bool sawContent() const override { return m_sawContent; }
    QString stopReason() const override { return m_stopReason; }
    QJsonArray assistantContent() const override;
    Usage usage() const { return m_usage; }

private:
    void openBlock(const QString &kind, QList<AgentEvent> &out);
    void closeBlock(QList<AgentEvent> &out);
    AgentEvent finish();

    bool m_started = false;
    bool m_finished = false;
    bool m_sawFinish = false;
    bool m_sawContent = false;
    QString m_stopReason;
    Usage m_usage;
    QString m_openKind;
    int m_blockIndex = -1;
    QString m_thinking;
    QString m_text;
    struct Call {
        QString id;
        QString name;
        QByteArray arguments;
    };
    QMap<int, Call> m_calls; // tool_calls by stream index
};

class CompatProvider : public IProvider {
public:
    // Waiting for a model on the user's own machine (see isLocal).
    static constexpr int kLocalFirstOutputMs = 60 * 60 * 1000;
    static constexpr int kLocalInactivityMs = 10 * 60 * 1000;

    CompatProvider(QNetworkAccessManager *nam, const ProviderSpec &spec);

    QString id() const override { return m_spec.id; }
    QString displayName() const override { return m_spec.name; }
    QList<ModelInfo> models() const override { return m_models; }
    bool isConfigured() const override;
    void setApiKey(const QString &key) override { m_apiKey = key; }
    void setModels(QList<ModelInfo> models) override { m_models = std::move(models); }
    void setBaseUrl(const QString &url) override { m_baseUrl = url; }
    ProviderStream *stream(const ChatRequest &request, QObject *parent) override;
    void testConnection(std::function<void(bool, QString)> done) override;
    void setTransportOptions(TransportOptions o) { m_options = o; }
    bool isLocal() const override;

protected:
    QNetworkAccessManager *m_nam;
    ProviderSpec m_spec;
    CompatOptions m_compat;
    QString m_apiKey;
    QString m_baseUrl;
    QList<ModelInfo> m_models;
    TransportOptions m_options;
};

} // namespace skyrix::openai
