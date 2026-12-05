#include "providers/anthropic/AnthropicProvider.h"

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

#include "providers/anthropic/AnthropicDecoder.h"
#include "providers/anthropic/AnthropicRequest.h"

#include <QTimer>

namespace skyrix::anthropic {

namespace {
QNetworkRequest makeRequest(const QUrl &url, const QString &apiKey)
{
    QNetworkRequest req(url);
    for (const auto &h : baseHeaders())
        req.setRawHeader(h.first, h.second);
    req.setRawHeader("x-api-key", apiKey.toUtf8());
    req.setAttribute(QNetworkRequest::Http2AllowedAttribute, true);
    // Responses stream; no total timeout. Inactivity is handled by the stream.
    req.setTransferTimeout(0);
    return req;
}

} // namespace

// ---------------------------------------------------------------------------

Provider::Provider(QNetworkAccessManager *nam, QUrl baseUrl)
    : m_nam(nam), m_baseUrl(std::move(baseUrl))
{
}

Provider::Provider(QNetworkAccessManager *nam, QString id, QString name)
    : m_id(std::move(id)), m_name(std::move(name)), m_nam(nam)
{
}

QString Provider::kDefaultBaseUrlStr() { return QString::fromLatin1(kDefaultBaseUrl); }

QList<ModelInfo> Provider::models() const { return m_models; }

ProviderStream *Provider::stream(const ChatRequest &request, QObject *parent)
{
    // Unknown model (catalog not loaded): send only what every model accepts.
    ModelInfo info;
    info.id = request.model;
    info.supportsCaching = true;
    for (const ModelInfo &m : m_models)
        if (m.id == request.model)
            info = m;
    const QJsonObject body = buildBody(request, info);
    QUrl url = m_baseUrl;
    url.setPath(url.path() + QStringLiteral("/v1/messages"));
    auto *s = new SseStream(
        m_nam, makeRequest(url, m_apiKey), QJsonDocument(body).toJson(QJsonDocument::Compact),
        [] { return std::make_unique<Decoder>(); }, m_options, parent);
    QTimer::singleShot(0, s, &SseStream::start); // let the caller connect signals first
    return s;
}

void Provider::testConnection(std::function<void(bool, QString)> done)
{
    QUrl url = m_baseUrl;
    url.setPath(url.path() + QStringLiteral("/v1/models"));
    QNetworkRequest req = makeRequest(url, m_apiKey);
    req.setTransferTimeout(15000);
    QNetworkReply *reply = m_nam->get(req);
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, done] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 200) {
            done(true, QObject::tr("Connected"));
            return;
        }
        const QJsonObject err =
            QJsonDocument::fromJson(reply->readAll()).object().value("error").toObject();
        QString msg = err.value("message").toString();
        if (msg.isEmpty())
            msg = status > 0 ? QObject::tr("HTTP %1").arg(status) : reply->errorString();
        done(false, msg);
    });
}

} // namespace skyrix::anthropic
