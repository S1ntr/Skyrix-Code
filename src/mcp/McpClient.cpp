#include "mcp/McpClient.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QTimer>
#include <QUrl>

namespace skyrix {

McpClient::McpClient(McpServerConfig config, QString projectRoot, QNetworkAccessManager *nam,
                     QObject *parent)
    : QObject(parent), m_config(std::move(config)), m_root(std::move(projectRoot)), m_nam(nam)
{
}

McpClient::~McpClient()
{
    if (m_transport) { // pending timers are children
        m_transport->disconnect(this);
        m_transport->close();
    }
}

void McpClient::start()
{
    if (m_state == State::Starting || m_state == State::Ready)
        return;
    if (!m_config.error.isEmpty()) {
        setState(State::Failed, m_config.error);
        return;
    }
    m_legacyTried = m_config.transport == McpServerConfig::Transport::Sse;
    m_authStatus = 0;
    m_authChallenge.clear();
    setState(State::Starting);
    connectTransport(m_config.transport == McpServerConfig::Transport::Sse);
}

void McpClient::connectTransport(bool legacySse)
{
    if (m_transport) {
        m_transport->disconnect(this);
        m_transport->close();
        m_transport.release()->deleteLater();
    }
    McpServerConfig c = m_config;
    if (legacySse)
        c.transport = McpServerConfig::Transport::Sse;
    m_transport = makeTransport(c, m_root, m_nam);
    if (auto *http = qobject_cast<HttpTransport *>(m_transport.get()); http && m_token)
        http->setBearer(m_token);
    connect(m_transport.get(), &McpTransport::opened, this, &McpClient::handshake);
    connect(m_transport.get(), &McpTransport::message, this, &McpClient::onMessage);
    connect(m_transport.get(), &McpTransport::failed, this, &McpClient::onFailed);
    m_transport->open();
}

void McpClient::stop()
{
    setState(State::Stopped); // first: callbacks see a stopped server
    failAll(tr("The server was stopped."));
    if (m_transport) {
        m_transport->disconnect(this);
        m_transport->close();
        m_transport.release()->deleteLater();
    }
    m_tools.clear();
    m_prompts.clear();
    m_hasPrompts = false;
    emit toolsChanged();
}

void McpClient::setState(State s, const QString &error)
{
    if (s == m_state && error == m_error)
        return;
    m_state = s;
    m_error = error;
    emit stateChanged();
}

void McpClient::failAll(const QString &error)
{
    const auto pending = std::exchange(m_pending, {});
    for (const Pending &p : pending) {
        p.timer->deleteLater();
        if (p.done)
            p.done({}, error);
    }
}

void McpClient::onFailed(const QString &error, int httpStatus)
{
    // A server that does not speak Streamable HTTP may still speak the older HTTP+SSE.
    if (m_state == State::Starting && !m_legacyTried &&
        m_config.transport == McpServerConfig::Transport::Http &&
        (httpStatus == 404 || httpStatus == 405)) {
        m_legacyTried = true;
        for (const Pending &p : std::exchange(m_pending, {}))
            p.timer->deleteLater(); // the handshake starts again on the new transport
        connectTransport(true);
        return;
    }
    QString text = error;
    if (m_transport && text.isEmpty())
        text = m_transport->diagnostics();
    if ((httpStatus == 401 || httpStatus == 403) && m_transport) {
        m_authStatus = httpStatus;
        m_authChallenge = m_transport->authChallenge();
        text = httpStatus == 401 ? tr("Sign-in required.")
                                 : tr("The sign-in lacks a permission the server asks for.");
    }
    if (m_state == State::Stopped)
        return;
    setState(State::Failed, text); // first: callbacks see a failed server
    failAll(text);
    m_tools.clear();
    m_prompts.clear();
    m_hasPrompts = false;
    emit toolsChanged();
}

qint64 McpClient::request(const QString &method, const QJsonObject &params, Callback done,
                          int timeoutMs)
{
    const qint64 id = m_next++;
    if (!m_transport || m_state == State::Failed || m_state == State::Stopped) {
        QTimer::singleShot(0, this, [done] {
            if (done)
                done({}, tr("The server is not running."));
        });
        return id;
    }
    Pending p;
    p.done = std::move(done);
    p.timer = new QTimer(this);
    p.timer->setSingleShot(true);
    connect(p.timer, &QTimer::timeout, this, [this, id] {
        const auto it = m_pending.find(id);
        if (it == m_pending.end())
            return;
        Callback cb = it->done;
        cancel(id);
        if (cb)
            cb({}, tr("The server did not answer in time."));
    });
    p.timer->start(timeoutMs);
    m_pending.insert(id, p);
    QJsonObject msg{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}};
    if (!params.isEmpty())
        msg.insert("params", params);
    m_transport->send(msg);
    return id;
}

void McpClient::cancel(qint64 id)
{
    const auto it = m_pending.find(id);
    if (it == m_pending.end())
        return;
    it->timer->deleteLater();
    m_pending.erase(it);
    notify(QStringLiteral("notifications/cancelled"),
           {{"requestId", id}, {"reason", QStringLiteral("cancelled by the user")}});
}

void McpClient::notify(const QString &method, const QJsonObject &params)
{
    if (!m_transport)
        return;
    QJsonObject msg{{"jsonrpc", "2.0"}, {"method", method}};
    if (!params.isEmpty())
        msg.insert("params", params);
    m_transport->send(msg);
}

void McpClient::onMessage(const QJsonObject &m)
{
    const bool hasId = m.contains("id") && !m.value("id").isNull();
    const QString method = m.value("method").toString();
    if (!method.isEmpty()) {
        if (!hasId) { // a notification
            if (method == QLatin1String("notifications/tools/list_changed") &&
                m_state == State::Ready)
                fetchTools({}, {});
            else if (method == QLatin1String("notifications/prompts/list_changed") && m_hasPrompts)
                fetchPrompts({}, {});
            return;
        }
        // A request of the server's.
        QJsonObject reply{{"jsonrpc", "2.0"}, {"id", m.value("id")}};
        if (method == QLatin1String("ping")) {
            reply.insert("result", QJsonObject());
        } else if (method == QLatin1String("roots/list")) {
            reply.insert("result",
                         QJsonObject{{"roots", QJsonArray{QJsonObject{
                                                   {"uri", QUrl::fromLocalFile(m_root).toString()},
                                                   {"name", QFileInfo(m_root).fileName()}}}}});
        } else {
            reply.insert("error",
                         QJsonObject{{"code", -32601}, {"message", "Method not supported"}});
        }
        if (m_transport)
            m_transport->send(reply);
        return;
    }
    if (!hasId)
        return;
    const qint64 id = m.value("id").toVariant().toLongLong();
    const auto it = m_pending.find(id);
    if (it == m_pending.end())
        return; // cancelled or timed out
    const Pending p = std::move(*it);
    m_pending.erase(it);
    p.timer->deleteLater();
    if (!p.done)
        return;
    if (m.contains("error")) {
        const QJsonObject e = m.value("error").toObject();
        QString text = e.value("message").toString();
        if (text.isEmpty())
            text = tr("Error %1").arg(e.value("code").toInt());
        p.done({}, text);
    } else {
        p.done(m.value("result").toObject(), {});
    }
}

void McpClient::handshake()
{
    const QJsonObject params{
        {"protocolVersion", protocolVersion()},
        {"capabilities", QJsonObject{{"roots", QJsonObject{{"listChanged", false}}}}},
        {"clientInfo", QJsonObject{{"name", "skyrix-code"},
                                   {"title", "Skyrix Code"},
                                   {"version", QCoreApplication::applicationVersion()}}}};
    request(
        QStringLiteral("initialize"), params,
        [this](const QJsonObject &result, const QString &error) {
            if (!error.isEmpty()) {
                if (m_state == State::Starting) // a fallback may already be under way
                    onFailed(error, 0);
                return;
            }
            const QJsonObject info = result.value("serverInfo").toObject();
            m_serverTitle = info.value("title").toString(info.value("name").toString());
            m_instructions = result.value("instructions").toString();
            const QString version = result.value("protocolVersion").toString();
            if (m_transport)
                m_transport->setProtocolVersion(version.isEmpty() ? protocolVersion() : version);
            notify(QStringLiteral("notifications/initialized"));
            // Prompts become slash commands; they never hold the server's tools back.
            m_hasPrompts = result.value("capabilities").toObject().contains("prompts");
            if (m_hasPrompts)
                fetchPrompts({}, {});
            if (result.value("capabilities").toObject().contains("tools"))
                fetchTools({}, {});
            else
                setState(State::Ready);
        },
        30000);
}

QList<McpPromptDef> parseMcpPrompts(const QJsonObject &listResult)
{
    QList<McpPromptDef> out;
    for (const auto &v : listResult.value("prompts").toArray()) {
        const QJsonObject o = v.toObject();
        McpPromptDef p;
        p.name = o.value("name").toString();
        if (p.name.isEmpty())
            continue;
        p.title = o.value("title").toString();
        p.description = o.value("description").toString();
        for (const auto &a : o.value("arguments").toArray()) {
            const QString n = a.toObject().value("name").toString();
            if (n.isEmpty())
                continue;
            p.arguments << n;
            if (a.toObject().value("required").toBool())
                p.required << n;
        }
        out << p;
    }
    return out;
}

QString mcpPromptText(const QJsonObject &getResult)
{
    QStringList parts;
    for (const auto &v : getResult.value("messages").toArray()) {
        const QJsonObject c = v.toObject().value("content").toObject();
        if (c.value("type").toString() == QLatin1String("text"))
            parts << c.value("text").toString();
        else if (c.value("type").toString() == QLatin1String("resource") &&
                 c.value("resource").toObject().contains("text"))
            parts << c.value("resource").toObject().value("text").toString();
    }
    return parts.join(QStringLiteral("\n\n")).trimmed();
}

QJsonObject mcpPromptArguments(const McpPromptDef &prompt, const QString &rest)
{
    QJsonObject out;
    QString left = rest.trimmed();
    for (qsizetype i = 0; i < prompt.arguments.size() && !left.isEmpty(); ++i) {
        if (i == prompt.arguments.size() - 1) {
            out.insert(prompt.arguments[i], left);
            break;
        }
        const qsizetype sp = left.indexOf(QLatin1Char(' '));
        out.insert(prompt.arguments[i], sp < 0 ? left : left.left(sp));
        left = sp < 0 ? QString() : left.mid(sp + 1).trimmed();
    }
    return out;
}

void McpClient::fetchPrompts(const QString &cursor, QList<McpPromptDef> sofar)
{
    if (cursor.isEmpty())
        ++m_promptsFetch;
    const int round = m_promptsFetch;
    QJsonObject params;
    if (!cursor.isEmpty())
        params.insert("cursor", cursor);
    request(
        QStringLiteral("prompts/list"), params,
        [this, round, sofar](const QJsonObject &result, const QString &error) mutable {
            if (round != m_promptsFetch || !error.isEmpty())
                return; // a newer round runs, or the server keeps the prompts it had
            sofar << parseMcpPrompts(result);
            const QString next = result.value("nextCursor").toString();
            if (!next.isEmpty() && sofar.size() < 2000) {
                fetchPrompts(next, sofar);
                return;
            }
            m_prompts = sofar;
            emit promptsChanged();
        },
        30000);
}

void McpClient::fetchTools(const QString &cursor, QList<McpToolDef> sofar)
{
    if (cursor.isEmpty())
        ++m_toolsFetch;
    const int round = m_toolsFetch;
    QJsonObject params;
    if (!cursor.isEmpty())
        params.insert("cursor", cursor);
    request(
        QStringLiteral("tools/list"), params,
        [this, round, sofar](const QJsonObject &result, const QString &error) mutable {
            if (round != m_toolsFetch)
                return;
            if (!error.isEmpty()) {
                if (m_state == State::Starting)
                    onFailed(tr("Listing its tools failed: %1").arg(error), 0);
                return;
            }
            for (const auto &v : result.value("tools").toArray()) {
                const QJsonObject o = v.toObject();
                McpToolDef t;
                t.name = o.value("name").toString();
                if (t.name.isEmpty())
                    continue;
                t.title = o.value("title").toString(
                    o.value("annotations").toObject().value("title").toString());
                t.description = o.value("description").toString();
                t.inputSchema = o.value("inputSchema").toObject();
                t.annotations = o.value("annotations").toObject();
                sofar << t;
            }
            const QString next = result.value("nextCursor").toString();
            if (!next.isEmpty() && sofar.size() < 2000) {
                fetchTools(next, sofar);
                return;
            }
            m_tools = sofar;
            emit toolsChanged(); // first: whoever sees "ready" finds the tools there
            setState(State::Ready);
        },
        30000);
}

} // namespace skyrix
