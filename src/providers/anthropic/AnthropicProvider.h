#pragma once

#include <QUrl>

#include "providers/IProvider.h"
#include "providers/SseStream.h"

class QNetworkAccessManager;

namespace skyrix::anthropic {

using TransportOptions = skyrix::TransportOptions;

class Provider : public IProvider {
public:
    explicit Provider(QNetworkAccessManager *nam, QUrl baseUrl = QUrl(kDefaultBaseUrlStr()));
    // Another server with the same API (the user's own provider): its id and name.
    Provider(QNetworkAccessManager *nam, QString id, QString name);
    static QString kDefaultBaseUrlStr();

    QString id() const override { return m_id; }
    QString displayName() const override { return m_name; }
    QList<ModelInfo> models() const override;
    bool isConfigured() const override { return !m_apiKey.isEmpty(); }
    void setApiKey(const QString &key) override { m_apiKey = key; }
    ProviderStream *stream(const ChatRequest &request, QObject *parent) override;
    void testConnection(std::function<void(bool, QString)> done) override;

    void setTransportOptions(TransportOptions o) { m_options = o; }
    // Model metadata fetched from GET /v1/models by the catalog.
    void setModels(QList<ModelInfo> models) override { m_models = std::move(models); }
    void setBaseUrl(const QString &url) override
    {
        m_baseUrl = QUrl(url.isEmpty() ? kDefaultBaseUrlStr() : url);
    }

private:
    QString m_id = QStringLiteral("anthropic");
    QString m_name = QStringLiteral("Anthropic");
    QNetworkAccessManager *m_nam;
    QUrl m_baseUrl;
    QString m_apiKey;
    TransportOptions m_options;
    QList<ModelInfo> m_models;
};

} // namespace skyrix::anthropic
