#pragma once

#include <QJsonArray>
#include <QNetworkRequest>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>

#include "providers/IProvider.h"
#include "providers/SseParser.h"

class QNetworkAccessManager;
class QNetworkReply;

namespace skyrix {

// Provider-specific translation of an SSE response into Skyrix events.
class StreamDecoder {
public:
    virtual ~StreamDecoder() = default;
    virtual QList<AgentEvent> consume(const SseEvent &sse) = 0;
    // The connection closed cleanly. APIs without an explicit terminator finish here.
    virtual QList<AgentEvent> streamEnded() { return {}; }
    virtual bool finished() const = 0;
    virtual bool sawContent() const = 0;
    virtual QString stopReason() const = 0;
    // The completed assistant turn to store and resend (only meaningful when finished()).
    virtual QJsonArray assistantContent() const = 0;
};

struct TransportOptions {
    int maxRetries = 3;               // only before the first content block
    int inactivityTimeoutMs = 120000; // long thinking pauses are normal
    int baseBackoffMs = 1000;
    // Until the first byte of the answer (0 = inactivityTimeoutMs): a model on the user's own
    // machine reads a long conversation for minutes before it sends anything.
    int firstOutputTimeoutMs = 0;
};

// One streaming POST with retries before the first content (429/5xx/dropped
// connection, honouring retry-after), an inactivity timeout and cancellation.
class SseStream : public ProviderStream {
    Q_OBJECT
public:
    using DecoderFactory = std::function<std::unique_ptr<StreamDecoder>()>;

    SseStream(QNetworkAccessManager *nam, QNetworkRequest request, QByteArray body,
              DecoderFactory makeDecoder, TransportOptions options, QObject *parent);
    void start();
    void cancel() override;

    // Maps an HTTP error response to (type, message). Types follow the Skyrix
    // convention used by the UI: authentication_error, rate_limit_error,
    // overloaded_error, otherwise the provider's own type or http_<status>.
    static QPair<QString, QString> parseHttpError(int status, const QByteArray &body);

private:
    void send();
    void onReadyRead();
    void onFinished();
    void fail(const QString &type, const QString &message, bool retryable);
    void finishOnce(bool ok);
    void scheduleRetry(int delayMs);
    void dropReply();
    bool emitAll(const QList<AgentEvent> &events); // false: stream ended by an error

    QNetworkAccessManager *m_nam;
    QNetworkRequest m_request;
    QByteArray m_body;
    DecoderFactory m_makeDecoder;
    std::unique_ptr<StreamDecoder> m_decoder;
    TransportOptions m_opt;
    QPointer<QNetworkReply> m_reply;
    QTimer m_inactivity;
    SseParser m_sse;
    QByteArray m_errorBody;
    int m_attempt = 0;
    bool m_heard = false; // this attempt got some of the answer
    bool m_done = false;
    bool m_cancelled = false;
};

} // namespace skyrix
