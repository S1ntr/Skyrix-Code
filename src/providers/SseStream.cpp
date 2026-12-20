#include "providers/SseStream.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>

namespace skyrix {

namespace {
bool retryableStatus(int status)
{
    return status == 408 || status == 409 || status == 429 || status >= 500;
}
} // namespace

SseStream::SseStream(QNetworkAccessManager *nam, QNetworkRequest request, QByteArray body,
                     DecoderFactory makeDecoder, TransportOptions options, QObject *parent)
    : ProviderStream(parent), m_nam(nam), m_request(std::move(request)), m_body(std::move(body)),
      m_makeDecoder(std::move(makeDecoder)), m_decoder(m_makeDecoder()), m_opt(options)
{
    m_request.setRawHeader("accept", "text/event-stream");
    m_request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    m_request.setAttribute(QNetworkRequest::Http2AllowedAttribute, true);
    m_request.setTransferTimeout(0); // responses stream; inactivity is handled below
    m_inactivity.setSingleShot(true);
    connect(&m_inactivity, &QTimer::timeout, this, [this] {
        dropReply();
        const bool reading = !m_heard && m_opt.firstOutputTimeoutMs > m_opt.inactivityTimeoutMs;
        fail(QStringLiteral("timeout"),
             reading ? tr("The model did not start answering within %n minute(s).", nullptr,
                          m_opt.firstOutputTimeoutMs / 60000)
                     : tr("The provider stopped responding."),
             !m_decoder->sawContent());
    });
}

QPair<QString, QString> SseStream::parseHttpError(int status, const QByteArray &body)
{
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    QJsonObject root = doc.object();
    if (doc.isArray())                       // Gemini sometimes wraps the error in an array
        root = doc.array().at(0).toObject(); // safe when empty
    const QJsonValue errVal = root.value("error");
    const QJsonObject err = errVal.toObject();
    QString message = err.value("message").toString();
    if (message.isEmpty() && errVal.isString())
        message = errVal.toString();
    if (message.isEmpty())
        message = root.value("message").toString();
    if (message.isEmpty())
        message = tr("HTTP %1").arg(status);

    QString type = err.value("type").toString();
    if (status == 401 || status == 403)
        type = type == QLatin1String("permission_error") ? type
                                                         : QStringLiteral("authentication_error");
    else if (status == 429)
        type = QStringLiteral("rate_limit_error");
    else if (status == 529 || status == 503)
        type = QStringLiteral("overloaded_error");
    if (type.isEmpty())
        type = err.value("status").toString(); // Google: e.g. INVALID_ARGUMENT
    if (type.isEmpty())
        type = QStringLiteral("http_%1").arg(status);
    return {type, message};
}

void SseStream::start()
{
    if (!m_done) // else stopped before it began
        send();
}

void SseStream::send()
{
    ++m_attempt;
    m_sse = SseParser();
    m_errorBody.clear();
    m_reply = m_nam->post(m_request, m_body);
    connect(m_reply, &QNetworkReply::readyRead, this, &SseStream::onReadyRead);
    connect(m_reply, &QNetworkReply::finished, this, &SseStream::onFinished);
    m_heard = false;
    m_inactivity.start(m_opt.firstOutputTimeoutMs > 0 ? m_opt.firstOutputTimeoutMs
                                                      : m_opt.inactivityTimeoutMs);
}

bool SseStream::emitAll(const QList<AgentEvent> &events)
{
    for (const AgentEvent &e : events) {
        if (e.type == AgentEvent::Type::Error) {
            // Mid-stream error event. Retry only if nothing was shown yet.
            if (e.retryable && !m_decoder->sawContent() && m_attempt <= m_opt.maxRetries) {
                m_decoder = m_makeDecoder();
                dropReply();
                scheduleRetry(m_opt.baseBackoffMs << (m_attempt - 1));
                return false;
            }
            emit event(e);
            dropReply();
            finishOnce(false);
            return false;
        }
        emit event(e);
    }
    return true;
}

void SseStream::onReadyRead()
{
    if (!m_reply || m_done)
        return;
    m_heard = true;
    m_inactivity.start(m_opt.inactivityTimeoutMs);
    const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray chunk = m_reply->readAll();
    if (status >= 400) {
        m_errorBody += chunk; // JSON error body, handled in onFinished
        return;
    }
    for (const SseEvent &sse : m_sse.feed(chunk)) {
        if (!emitAll(m_decoder->consume(sse)))
            return;
        if (m_decoder->finished()) {
            dropReply();
            finishOnce(true);
            return;
        }
    }
}

void SseStream::dropReply()
{
    if (!m_reply)
        return;
    QNetworkReply *r = m_reply;
    m_reply.clear();
    r->disconnect(this);
    r->abort();
    r->deleteLater();
}

void SseStream::onFinished()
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
        const auto [type, msg] = parseHttpError(status, m_errorBody);
        if (retryableStatus(status) && m_attempt <= m_opt.maxRetries) {
            int delay = m_opt.baseBackoffMs << (m_attempt - 1);
            bool okNum = false;
            const double seconds = reply->rawHeader("retry-after").toDouble(&okNum);
            if (okNum)
                delay = int(seconds * 1000);
            scheduleRetry(delay);
            return;
        }
        fail(type, msg, false);
        return;
    }

    // Flush a final event without a trailing blank line, then let the decoder
    // finish APIs that have no explicit terminator.
    QList<AgentEvent> tail;
    for (const SseEvent &sse : m_sse.finish())
        tail += m_decoder->consume(sse);
    if (reply->error() == QNetworkReply::NoError)
        tail += m_decoder->streamEnded();
    if (!emitAll(tail))
        return;
    if (m_decoder->finished()) {
        finishOnce(true);
        return;
    }
    // Dropped connection mid-stream.
    if (!m_decoder->sawContent() && m_attempt <= m_opt.maxRetries) {
        m_decoder = m_makeDecoder();
        scheduleRetry(m_opt.baseBackoffMs << (m_attempt - 1));
        return;
    }
    fail(QStringLiteral("connection"),
         reply->error() != QNetworkReply::NoError ? reply->errorString()
                                                  : tr("The response ended unexpectedly."),
         false);
}

void SseStream::scheduleRetry(int delayMs)
{
    m_inactivity.stop();
    QTimer::singleShot(qMax(0, delayMs), this, [this] {
        if (!m_done && !m_cancelled)
            send();
    });
}

void SseStream::fail(const QString &type, const QString &message, bool retryable)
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

void SseStream::finishOnce(bool ok)
{
    if (m_done)
        return;
    m_done = true;
    m_inactivity.stop();
    emit finished(ok, ok ? m_decoder->assistantContent() : QJsonArray(), m_decoder->stopReason());
}

void SseStream::cancel()
{
    if (m_done)
        return;
    m_cancelled = true;
    dropReply();
    finishOnce(false);
}

} // namespace skyrix
