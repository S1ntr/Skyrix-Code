#include "providers/anthropic/AnthropicProvider.h"

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

#include "providers/anthropic/AnthropicRequest.h"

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

bool retryableStatus(int status)
{
    return status == 408 || status == 409 || status == 429 || status >= 500;
}
} // namespace

// ---------------------------------------------------------------------------

Stream::Stream(QNetworkAccessManager *nam, QUrl url, QByteArray body, QString apiKey,
               TransportOptions options, QObject *parent)
    : ProviderStream(parent), m_nam(nam), m_url(std::move(url)), m_body(std::move(body)),
      m_apiKey(std::move(apiKey)), m_opt(options)
{
    m_inactivity.setSingleShot(true);
    m_inactivity.setInterval(m_opt.inactivityTimeoutMs);
    connect(&m_inactivity, &QTimer::timeout, this, [this] {
        dropReply();
        fail(QStringLiteral("timeout"), tr("The provider stopped responding."),
             !m_decoder.sawContent());
    });
}

void Stream::start()
{
    send();
}

void Stream::send()
{
    ++m_attempt;
    m_sse = SseParser();
    m_errorBody.clear();
    m_reply = m_nam->post(makeRequest(m_url, m_apiKey), m_body);
    connect(m_reply, &QNetworkReply::readyRead, this, &Stream::onReadyRead);
    connect(m_reply, &QNetworkReply::finished, this, &Stream::onFinished);
    m_inactivity.start();
}

void Stream::onReadyRead()
{
    if (!m_reply || m_done)
        return;
    m_inactivity.start();
    const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray chunk = m_reply->readAll();
    if (status >= 400) {
        m_errorBody += chunk; // JSON error body, handled in onFinished
        return;
    }
    for (const SseEvent &sse : m_sse.feed(chunk)) {
        const QList<AgentEvent> events = m_decoder.consume(sse);
        for (const AgentEvent &e : events) {
            if (e.type == AgentEvent::Type::Error) {
                // Mid-stream error event. Retry only if nothing was shown yet.
                if (e.retryable && m_attempt <= m_opt.maxRetries) {
                    m_decoder = Decoder();
                    dropReply();
                    scheduleRetry(m_opt.baseBackoffMs << (m_attempt - 1));
                    return;
                }
                emit event(e);
                dropReply();
                finishOnce(false);
                return;
            }
            emit event(e);
        }
        if (m_decoder.finished()) {
            dropReply();
            finishOnce(true);
            return;
        }
    }
}

void Stream::dropReply()
{
    if (!m_reply)
        return;
    QNetworkReply *r = m_reply;
    m_reply.clear();
    r->disconnect(this);
    r->abort();
    r->deleteLater();
}

void Stream::onFinished()
{
    if (!m_reply)
        return;
    QNetworkReply *reply = m_reply;
    m_reply.clear();
    reply->deleteLater();
    if (m_done || m_cancelled)
        return;

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status >= 400) {
        m_errorBody += reply->readAll();
        const QJsonObject err =
            QJsonDocument::fromJson(m_errorBody).object().value("error").toObject();
        const QString type = err.value("type").toString(QStringLiteral("http_%1").arg(status));
        const QString msg = err.value("message").toString(tr("HTTP %1").arg(status));
        if (retryableStatus(status) && m_attempt <= m_opt.maxRetries) {
            int delay = m_opt.baseBackoffMs << (m_attempt - 1);
            const QByteArray ra = reply->rawHeader("retry-after");
            bool okNum = false;
            const double seconds = ra.toDouble(&okNum);
            if (okNum)
                delay = int(seconds * 1000);
            scheduleRetry(delay);
            return;
        }
        fail(type, msg, false);
        return;
    }

    // Flush a final event without a trailing blank line.
    for (const SseEvent &sse : m_sse.finish())
        for (const AgentEvent &e : m_decoder.consume(sse))
            emit event(e);
    if (m_decoder.finished()) {
        finishOnce(true);
        return;
    }
    if (reply->error() != QNetworkReply::NoError || !m_decoder.finished()) {
        // Dropped connection mid-stream.
        if (!m_decoder.sawContent() && m_attempt <= m_opt.maxRetries) {
            m_decoder = Decoder();
            scheduleRetry(m_opt.baseBackoffMs << (m_attempt - 1));
            return;
        }
        fail(QStringLiteral("connection"), reply->errorString(), false);
    }
}

void Stream::scheduleRetry(int delayMs)
{
    m_inactivity.stop();
    QTimer::singleShot(qMax(0, delayMs), this, [this] {
        if (!m_done && !m_cancelled)
            send();
    });
}

void Stream::fail(const QString &type, const QString &message, bool retryable)
{
    if (m_done)
        return;
    AgentEvent e;
    e.type = AgentEvent::Type::Error;
    e.errorType = type;
    e.text = message;
    e.retryable = retryable;
    emit event(e);
    finishOnce(false);
}

void Stream::finishOnce(bool ok)
{
    if (m_done)
        return;
    m_done = true;
    m_inactivity.stop();
    emit finished(ok, ok ? m_decoder.assistantContent() : QJsonArray(), m_decoder.stopReason());
}

void Stream::cancel()
{
    if (m_done)
        return;
    m_cancelled = true;
    dropReply();
    finishOnce(false);
}

// ---------------------------------------------------------------------------

Provider::Provider(QNetworkAccessManager *nam, QUrl baseUrl) : m_nam(nam), m_baseUrl(std::move(baseUrl))
{
}

QString Provider::kDefaultBaseUrlStr()
{
    return QString::fromLatin1(kDefaultBaseUrl);
}

QList<ModelInfo> Provider::models() const
{
    return m_models;
}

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
    auto *s = new Stream(m_nam, url, QJsonDocument(body).toJson(QJsonDocument::Compact), m_apiKey,
                         m_options, parent);
    QTimer::singleShot(0, s, &Stream::start); // let the caller connect signals first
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
