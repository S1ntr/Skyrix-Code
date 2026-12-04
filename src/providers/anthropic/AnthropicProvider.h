#pragma once

#include <QPointer>
#include <QTimer>
#include <QUrl>

#include "providers/IProvider.h"
#include "providers/SseParser.h"
#include "providers/anthropic/AnthropicDecoder.h"

class QNetworkAccessManager;
class QNetworkReply;

namespace skyrix::anthropic {

struct TransportOptions {
    int maxRetries = 3;               // only before the first content block
    int inactivityTimeoutMs = 120000; // long thinking pauses are normal; ping keeps it alive
    int baseBackoffMs = 1000;
};

class Stream : public ProviderStream {
    Q_OBJECT
public:
    Stream(QNetworkAccessManager *nam, QUrl url, QByteArray body, QString apiKey,
           TransportOptions options, QObject *parent);
    void start();
    void cancel() override;

private:
    void send();
    void onReadyRead();
    void onFinished();
    void fail(const QString &type, const QString &message, bool retryable);
    void finishOnce(bool ok);
    void scheduleRetry(int delayMs);
    void dropReply();

    QNetworkAccessManager *m_nam;
    QUrl m_url;
    QByteArray m_body;
    QString m_apiKey;
    TransportOptions m_opt;
    QPointer<QNetworkReply> m_reply;
    QTimer m_inactivity;
    SseParser m_sse;
    Decoder m_decoder;
    QByteArray m_errorBody;
    int m_attempt = 0;
    bool m_done = false;
    bool m_cancelled = false;
};

class Provider : public IProvider {
public:
    explicit Provider(QNetworkAccessManager *nam, QUrl baseUrl = QUrl(kDefaultBaseUrlStr()));
    static QString kDefaultBaseUrlStr();

    QString id() const override { return QStringLiteral("anthropic"); }
    QString displayName() const override { return QStringLiteral("Anthropic"); }
    QList<ModelInfo> models() const override;
    bool isConfigured() const override { return !m_apiKey.isEmpty(); }
    void setApiKey(const QString &key) override { m_apiKey = key; }
    ProviderStream *stream(const ChatRequest &request, QObject *parent) override;
    void testConnection(std::function<void(bool, QString)> done) override;

    void setTransportOptions(TransportOptions o) { m_options = o; }
    // Model metadata fetched from GET /v1/models by the catalog.
    void setModels(QList<ModelInfo> models) { m_models = std::move(models); }

private:
    QNetworkAccessManager *m_nam;
    QUrl m_baseUrl;
    QString m_apiKey;
    TransportOptions m_options;
    QList<ModelInfo> m_models;
};

} // namespace skyrix::anthropic
