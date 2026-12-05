#pragma once

#include <QJsonObject>
#include <QMap>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QUrl>

#include "mcp/McpConfig.h"
#include "platform/ProcessTree.h"
#include "providers/SseParser.h"

#include <functional>
#include <memory>

class QNetworkReply;
class QNetworkRequest;

namespace skyrix {

// Carries JSON-RPC messages to and from one MCP server. Never blocks: everything is
// signal driven. After failed() or closed() the transport is done.
class McpTransport : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void open() = 0;
    virtual void send(const QJsonObject &message) = 0;
    virtual void close() = 0;
    // Negotiated version, sent with every HTTP request after initialize.
    virtual void setProtocolVersion(const QString &version) { Q_UNUSED(version); }
    // Recent stderr of a local server (for errors), empty otherwise.
    virtual QString diagnostics() const { return {}; }
    // WWW-Authenticate of the last 401/403 (remote servers that need a sign-in).
    virtual QByteArray authChallenge() const { return {}; }

signals:
    void opened();
    void message(const QJsonObject &message);
    // `httpStatus` > 0 when an HTTP request failed with that status.
    void failed(const QString &error, int httpStatus = 0);
};

// A local server: newline-delimited JSON over stdin/stdout, stderr is its log.
class StdioTransport : public McpTransport {
    Q_OBJECT
public:
    StdioTransport(McpServerConfig config, QString workingDir, QObject *parent = nullptr);
    ~StdioTransport() override;
    void open() override;
    void send(const QJsonObject &message) override;
    void close() override;
    QString diagnostics() const override;

private:
    void launch(const QString &program);
    void readOut();

    McpServerConfig m_config;
    QString m_dir;
    QProcess m_process;
    ProcessTree m_tree;
    QByteArray m_buffer;
    QByteArray m_stderr; // tail
    bool m_closing = false;
};

// Streamable HTTP: one POST per message; the answer comes as JSON or as an SSE stream.
// With `legacySse` the 2024-11-05 HTTP+SSE transport: a GET stream whose first event
// names the endpoint for POSTs, answers arrive on the stream.
class HttpTransport : public McpTransport {
    Q_OBJECT
public:
    HttpTransport(QUrl url, QMap<QString, QString> headers, bool legacySse,
                  QNetworkAccessManager *nam, QObject *parent = nullptr);
    ~HttpTransport() override;
    void open() override;
    void send(const QJsonObject &message) override;
    void close() override;
    void setProtocolVersion(const QString &version) override { m_version = version; }
    QString sessionId() const { return m_session; }
    QByteArray authChallenge() const override { return m_challenge; }
    // The OAuth access token to send (asked for each request, so a refresh applies at once);
    // a configured Authorization header wins.
    void setBearer(std::function<QString()> token) { m_bearer = std::move(token); }

private:
    QNetworkReply *post(const QUrl &url, const QJsonObject &message);
    void addHeaders(QNetworkRequest &req) const;
    void readStream(QNetworkReply *reply, SseParser &parser, bool legacy);
    void dispatch(const QByteArray &json);

    QUrl m_url;
    QMap<QString, QString> m_headers;
    bool m_legacy;
    QPointer<QNetworkAccessManager> m_nam;
    QString m_session;
    QString m_version;
    QByteArray m_challenge;
    std::function<QString()> m_bearer;
    QUrl m_endpoint;                  // legacy: where to POST
    QPointer<QNetworkReply> m_stream; // legacy: the GET stream
    SseParser m_streamParser;
    bool m_closed = false;
};

std::unique_ptr<McpTransport> makeTransport(const McpServerConfig &config,
                                            const QString &workingDir, QNetworkAccessManager *nam);

} // namespace skyrix
