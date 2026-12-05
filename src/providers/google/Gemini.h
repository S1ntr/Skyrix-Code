#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>

#include "providers/EffortRetry.h"
#include "providers/IProvider.h"
#include "providers/SseStream.h"

class QNetworkAccessManager;

namespace skyrix::gemini {

inline constexpr const char *kDefaultBaseUrl = "https://generativelanguage.googleapis.com";

// Body for POST /v1beta/models/{model}:streamGenerateContent?alt=sse. History
// uses Skyrix block arrays; text blocks become parts and keep their
// `thoughtSignature`, thinking blocks are not resent.
// A tool's JSON Schema reduced to what Gemini's function declarations accept.
QJsonObject schema(const QJsonObject &jsonSchema);
QJsonObject buildBody(const ChatRequest &request, const ModelInfo &model);

// Each SSE event is a GenerateContentResponse chunk. Parts with `thought: true`
// are thought summaries; finishReason + usageMetadata end the response and the
// stream closes without a terminator (see streamEnded).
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

    bool m_started = false;
    bool m_finished = false;
    bool m_sawFinish = false;
    bool m_sawContent = false;
    bool m_sawFunctionCall = false;
    QString m_stopReason;
    Usage m_usage;
    QString m_openKind;
    int m_blockIndex = -1;
    QString m_thinking;
    QString m_text;
    QString m_signature;        // thoughtSignature of the answer, resent with it
    QList<QJsonObject> m_calls; // functionCall parts as tool_use blocks
};

class Provider : public IProvider {
public:
    explicit Provider(QNetworkAccessManager *nam, QString baseUrl = {});

    QString id() const override { return QStringLiteral("google"); }
    QString displayName() const override { return QStringLiteral("Google Gemini"); }
    // Thinking models (as the model list says) are offered an effort; one whose API refuses
    // the level is remembered without (EffortRetryStream).
    QList<ModelInfo> models() const override;
    bool isConfigured() const override { return !m_apiKey.isEmpty(); }
    void setApiKey(const QString &key) override { m_apiKey = key; }
    void setModels(QList<ModelInfo> models) override { m_models = std::move(models); }
    void setBaseUrl(const QString &url) override { m_baseUrl = url; }
    ProviderStream *stream(const ChatRequest &request, QObject *parent) override;
    void testConnection(std::function<void(bool, QString)> done) override;
    void setTransportOptions(TransportOptions o) { m_options = o; }
    void setEffortMemory(std::shared_ptr<EffortMemory> m) { m_effort = std::move(m); }

private:
    QString base() const;
    QNetworkAccessManager *m_nam;
    QString m_baseUrl;
    QString m_apiKey;
    QList<ModelInfo> m_models;
    TransportOptions m_options;
    std::shared_ptr<EffortMemory> m_effort;
};

} // namespace skyrix::gemini
