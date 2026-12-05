#include "mcp/McpTransport.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>

#include <memory>

namespace skyrix {

namespace {
constexpr qsizetype kStderrTail = 4096;
constexpr qsizetype kMaxLine = qsizetype(64) * 1024 * 1024; // a runaway server, not a message
} // namespace

// --- stdio ---------------------------------------------------------------------------

StdioTransport::StdioTransport(McpServerConfig config, QString workingDir, QObject *parent)
    : McpTransport(parent), m_config(std::move(config)), m_dir(std::move(workingDir))
{
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&m_process, &QProcess::started, this, &McpTransport::opened);
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &StdioTransport::readOut);
    connect(&m_process, &QProcess::readyReadStandardError, this, [this] {
        m_stderr += m_process.readAllStandardError();
        if (m_stderr.size() > kStderrTail)
            m_stderr = m_stderr.right(kStderrTail);
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart && !m_closing)
            emit failed(
                tr("Could not start %1: %2").arg(m_config.command, m_process.errorString()));
    });
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        if (m_closing)
            return;
        const QString log = diagnostics().trimmed().section(QLatin1Char('\n'), -1);
        emit failed(log.isEmpty() ? tr("The server exited (code %1).").arg(code)
                                  : tr("The server exited (code %1): %2").arg(code).arg(log));
    });
}

StdioTransport::~StdioTransport()
{
    m_closing = true;
    if (m_process.state() != QProcess::NotRunning) {
        m_tree.kill();
        m_process.waitForFinished(1000); // already killed: returns at once
    }
}

void StdioTransport::open()
{
    // Finding a program in a long PATH can take a while (Windows tries every PATHEXT
    // suffix in every folder): off the UI thread.
    const QString cmd = m_config.command;
    QString path = m_config.env.value(QStringLiteral("PATH"));
    if (path.isEmpty())
        path = QProcessEnvironment::systemEnvironment().value(QStringLiteral("PATH"));
    const QString dir = m_dir;
    QPointer<StdioTransport> self(this);
    QThreadPool::globalInstance()->start([self, cmd, path, dir] {
        QString program = cmd;
        if (QFileInfo(cmd).isRelative() && !cmd.contains(QLatin1Char('/')) &&
            !cmd.contains(QLatin1Char('\\'))) {
            program = QStandardPaths::findExecutable(
                cmd, path.split(QDir::listSeparator(), Qt::SkipEmptyParts));
        } else if (QFileInfo(cmd).isRelative()) {
            program = QDir(dir).absoluteFilePath(cmd);
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, program] {
                if (self)
                    self->launch(program);
            },
            Qt::QueuedConnection);
    });
}

void StdioTransport::launch(const QString &program)
{
    if (m_closing)
        return;
    if (program.isEmpty()) {
        emit failed(
            tr("%1 was not found. Install it or put its folder on PATH.").arg(m_config.command));
        return;
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (auto it = m_config.env.begin(); it != m_config.env.end(); ++it)
        env.insert(it.key(), it.value());
    m_process.setProcessEnvironment(env);
    m_process.setWorkingDirectory(
        m_config.cwd.isEmpty() ? m_dir : QDir(m_dir).absoluteFilePath(m_config.cwd));
    m_tree.attach(m_process);
    m_process.start(program, m_config.args);
}

void StdioTransport::readOut()
{
    m_buffer += m_process.readAllStandardOutput();
    qsizetype nl;
    while ((nl = m_buffer.indexOf('\n')) >= 0) {
        const QByteArray line = m_buffer.left(nl).trimmed();
        m_buffer.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (doc.isObject())
            emit message(doc.object());
        else if (doc.isArray())
            for (const auto &v : doc.array())
                emit message(v.toObject());
        // Anything else is noise a server should not print; ignored.
    }
    if (m_buffer.size() > kMaxLine) {
        m_buffer.clear();
        emit failed(tr("The server sent a message that is too large."));
    }
}

void StdioTransport::send(const QJsonObject &message)
{
    if (m_process.state() != QProcess::Running)
        return;
    m_process.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void StdioTransport::close()
{
    if (m_closing)
        return;
    m_closing = true;
    if (m_process.state() == QProcess::NotRunning)
        return;
    // Closing stdin asks the server to exit; whatever is left of the tree goes shortly after.
    m_process.closeWriteChannel();
    QTimer::singleShot(1500, this, [this] {
        if (m_process.state() != QProcess::NotRunning)
            m_tree.kill();
    });
}

QString StdioTransport::diagnostics() const { return QString::fromUtf8(m_stderr); }

// --- HTTP ----------------------------------------------------------------------------

HttpTransport::HttpTransport(QUrl url, QMap<QString, QString> headers, bool legacySse,
                             QNetworkAccessManager *nam, QObject *parent)
    : McpTransport(parent), m_url(std::move(url)), m_headers(std::move(headers)),
      m_legacy(legacySse), m_nam(nam)
{
}

HttpTransport::~HttpTransport()
{
    m_closed = true;
    if (m_stream) {
        m_stream->disconnect(this);
        m_stream->abort();
        m_stream->deleteLater();
    }
}

void HttpTransport::open()
{
    if (!m_nam) {
        QTimer::singleShot(0, this, [this] { emit failed(tr("No network access.")); });
        return;
    }
    if (!m_legacy) {
        QTimer::singleShot(0, this, &McpTransport::opened); // nothing to connect first
        return;
    }
    QNetworkRequest req(m_url);
    req.setRawHeader("Accept", "text/event-stream");
    addHeaders(req);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    m_stream = m_nam->get(req);
    connect(m_stream, &QNetworkReply::readyRead, this,
            [this] { readStream(m_stream, m_streamParser, true); });
    connect(m_stream, &QNetworkReply::finished, this, [this] {
        QNetworkReply *r = m_stream;
        if (!r)
            return;
        r->deleteLater();
        if (m_closed)
            return;
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401 || status == 403)
            m_challenge = r->rawHeader("WWW-Authenticate");
        emit failed(r->error() != QNetworkReply::NoError
                        ? tr("Connection failed: %1").arg(r->errorString())
                        : tr("The server closed the event stream."),
                    status >= 400 ? status : 0);
    });
}

void HttpTransport::addHeaders(QNetworkRequest &req) const
{
    bool auth = false;
    for (auto it = m_headers.begin(); it != m_headers.end(); ++it) {
        req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
        auth = auth || it.key().compare(QLatin1String("Authorization"), Qt::CaseInsensitive) == 0;
    }
    if (!auth && m_bearer)
        if (const QString token = m_bearer(); !token.isEmpty())
            req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
}

QNetworkReply *HttpTransport::post(const QUrl &url, const QJsonObject &message)
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
    req.setRawHeader("Accept", "application/json, text/event-stream");
    addHeaders(req);
    if (!m_session.isEmpty())
        req.setRawHeader("Mcp-Session-Id", m_session.toUtf8());
    if (!m_version.isEmpty())
        req.setRawHeader("MCP-Protocol-Version", m_version.toUtf8());
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(message).toJson(QJsonDocument::Compact));
    reply->setParent(this); // aborted with the transport
    return reply;
}

void HttpTransport::dispatch(const QByteArray &json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (doc.isObject())
        emit message(doc.object());
    else if (doc.isArray())
        for (const auto &v : doc.array())
            emit message(v.toObject());
}

void HttpTransport::readStream(QNetworkReply *reply, SseParser &parser, bool legacy)
{
    for (const SseEvent &e : parser.feed(reply->readAll())) {
        if (legacy && e.event == QLatin1String("endpoint")) {
            const bool first = m_endpoint.isEmpty();
            m_endpoint = m_url.resolved(QUrl(QString::fromUtf8(e.data).trimmed()));
            if (first)
                emit opened();
        } else if (e.event.isEmpty() || e.event == QLatin1String("message")) {
            dispatch(e.data);
        }
    }
}

void HttpTransport::send(const QJsonObject &msg)
{
    if (m_closed || !m_nam)
        return;
    if (m_legacy && m_endpoint.isEmpty())
        return;
    QNetworkReply *reply = post(m_legacy ? m_endpoint : m_url, msg);
    auto parser = std::make_shared<SseParser>();
    const bool isRequest = msg.contains("method") && msg.contains("id");
    const QString method = msg.value("method").toString();
    const QJsonValue id = msg.value("id");
    auto isStream = [reply] {
        return reply->header(QNetworkRequest::ContentTypeHeader)
            .toString()
            .startsWith(QLatin1String("text/event-stream"));
    };
    connect(reply, &QNetworkReply::readyRead, this, [this, reply, parser, isStream] {
        if (!m_legacy && isStream())
            readStream(reply, *parser, false);
    });
    connect(
        reply, &QNetworkReply::finished, this,
        [this, reply, parser, isStream, isRequest, method, id] {
            reply->deleteLater();
            if (m_closed)
                return;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray session = reply->rawHeader("Mcp-Session-Id");
            if (!session.isEmpty())
                m_session = QString::fromUtf8(session);
            if (status >= 200 && status < 300 && reply->error() == QNetworkReply::NoError) {
                if (m_legacy)
                    return; // answers come on the event stream
                if (isStream()) {
                    readStream(reply, *parser, false);
                    for (const SseEvent &e : parser->finish())
                        if (e.event.isEmpty() || e.event == QLatin1String("message"))
                            dispatch(e.data);
                } else {
                    dispatch(reply->readAll());
                }
                return;
            }
            QString error =
                status > 0 ? QStringLiteral("HTTP %1").arg(status) : reply->errorString();
            const QByteArray body = reply->readAll().left(300).trimmed();
            if (!body.isEmpty() && status > 0)
                error += QStringLiteral(": ") + QString::fromUtf8(body);
            // Not signed in (any more), or the token lacks a scope: the connection is done, the
            // host signs in or refreshes and connects again.
            if (status == 401 || status == 403) {
                m_challenge = reply->rawHeader("WWW-Authenticate");
                if (status == 401 || m_challenge.contains("insufficient_scope")) {
                    emit failed(error, status);
                    return;
                }
            }
            // The handshake failing, or the session gone: the connection is done.
            if (method == QLatin1String("initialize") || (status == 404 && !m_session.isEmpty())) {
                emit failed(error, status);
                return;
            }
            if (isRequest)
                emit message(
                    QJsonObject{{"jsonrpc", "2.0"},
                                {"id", id},
                                {"error", QJsonObject{{"code", -32000}, {"message", error}}}});
        });
}

void HttpTransport::close()
{
    if (m_closed)
        return;
    m_closed = true;
    if (m_stream) {
        m_stream->disconnect(this);
        m_stream->abort();
    }
    // Ends the server's session (servers that do not allow it answer 405; either way done).
    if (!m_legacy && !m_session.isEmpty() && m_nam) {
        QNetworkRequest req(m_url);
        req.setRawHeader("Mcp-Session-Id", m_session.toUtf8());
        addHeaders(req);
        QNetworkReply *r = m_nam->deleteResource(req);
        connect(r, &QNetworkReply::finished, r, &QObject::deleteLater);
    }
}

std::unique_ptr<McpTransport> makeTransport(const McpServerConfig &config,
                                            const QString &workingDir, QNetworkAccessManager *nam)
{
    switch (config.transport) {
    case McpServerConfig::Transport::Stdio:
        return std::make_unique<StdioTransport>(config, workingDir);
    case McpServerConfig::Transport::Http:
        return std::make_unique<HttpTransport>(QUrl(config.url), config.headers, false, nam);
    case McpServerConfig::Transport::Sse:
        return std::make_unique<HttpTransport>(QUrl(config.url), config.headers, true, nam);
    }
    return nullptr;
}

} // namespace skyrix
