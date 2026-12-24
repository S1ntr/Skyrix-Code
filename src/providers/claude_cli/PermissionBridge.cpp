#include "providers/claude_cli/PermissionBridge.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QUuid>

namespace skyrix::claudecli {

namespace {

constexpr qsizetype kMaxRequest = qsizetype(8) * 1024 * 1024;

QByteArray statusText(int status)
{
    switch (status) {
    case 200:
        return "OK";
    case 202:
        return "Accepted";
    case 400:
        return "Bad Request";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    default:
        return "Error";
    }
}

// The tool input as documented for the prompt tool is not published field by field:
// accept the usual spellings.
QString firstString(const QJsonObject &o, std::initializer_list<const char *> keys)
{
    for (const char *k : keys) {
        const QString v = o.value(QLatin1String(k)).toString();
        if (!v.isEmpty())
            return v;
    }
    return {};
}

} // namespace

PermissionBridge::PermissionBridge(QObject *parent) : QObject(parent)
{
    connect(&m_server, &QTcpServer::newConnection, this, &PermissionBridge::onConnection);
}

PermissionBridge::~PermissionBridge()
{
    denyAll(tr("Skyrix ended the turn."));
    // Sockets belong to the server, which goes last: they must not call back into a
    // half-destroyed bridge.
    const QList<QTcpSocket *> sockets = m_server.findChildren<QTcpSocket *>();
    for (QTcpSocket *s : sockets)
        s->disconnect(this);
    m_server.close();
    if (!m_configFile.isEmpty())
        QFile::remove(m_configFile);
}

QString PermissionBridge::writeConfigFile()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    QFile f(QDir(dir).filePath(QStringLiteral("skyrix-mcp-%1.json").arg(m_secret)));
    // Owner-only before any content is written.
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return {};
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (f.write(mcpConfig().toUtf8()) < 0)
        return {};
    f.close();
    m_configFile = f.fileName();
    return m_configFile;
}

bool PermissionBridge::listen()
{
    m_secret = QUuid::createUuid().toString(QUuid::Id128);
    return m_server.listen(QHostAddress::LocalHost, 0);
}

QString PermissionBridge::url() const
{
    return QStringLiteral("http://127.0.0.1:%1/mcp/%2").arg(m_server.serverPort()).arg(m_secret);
}

QString PermissionBridge::mcpConfig() const
{
    // A long per-server timeout: the user may take a while to decide.
    const QJsonObject server{{"type", "http"}, {"url", url()}, {"timeout", 86400000}};
    return QString::fromUtf8(
        QJsonDocument(QJsonObject{{"mcpServers", QJsonObject{{"skyrix", server}}}})
            .toJson(QJsonDocument::Compact));
}

void PermissionBridge::onConnection()
{
    while (QTcpSocket *s = m_server.nextPendingConnection()) {
        connect(s, &QTcpSocket::readyRead, this, [this, s] { onReadyRead(s); });
        connect(s, &QTcpSocket::disconnected, this, [this, s] {
            m_buffers.remove(s);
            s->deleteLater();
        });
    }
}

void PermissionBridge::onReadyRead(QTcpSocket *s)
{
    QByteArray &buf = m_buffers[s];
    buf += s->readAll();
    if (buf.size() > kMaxRequest) {
        s->abort();
        return;
    }
    // One connection may carry several requests in a row (keep-alive).
    for (;;) {
        const qsizetype headerEnd = buf.indexOf("\r\n\r\n");
        if (headerEnd < 0)
            return;
        const QList<QByteArray> lines = buf.left(headerEnd).split('\n');
        const QList<QByteArray> requestLine = lines.value(0).trimmed().split(' ');
        qsizetype length = 0;
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const QByteArray l = lines[i].trimmed();
            const qsizetype colon = l.indexOf(':');
            if (colon > 0 && l.left(colon).trimmed().toLower() == "content-length")
                length = l.mid(colon + 1).trimmed().toLongLong();
        }
        if (buf.size() < headerEnd + 4 + length)
            return;
        const QByteArray body = buf.mid(headerEnd + 4, length);
        buf.remove(0, headerEnd + 4 + length);
        handle(s, requestLine.value(0), requestLine.value(1), body);
    }
}

void PermissionBridge::reply(QTcpSocket *s, int status, const QByteArray &body,
                             const QByteArray &contentType)
{
    if (!s || s->state() != QAbstractSocket::ConnectedState)
        return;
    QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + ' ' + statusText(status) + "\r\n";
    if (!body.isEmpty())
        out += "Content-Type: " + contentType + "\r\n";
    out += "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
    s->write(out);
}

QJsonObject PermissionBridge::rpcResult(const QJsonValue &id, const QJsonObject &result) const
{
    return QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}};
}

void PermissionBridge::handle(QTcpSocket *s, const QByteArray &method, const QByteArray &path,
                              const QByteArray &body)
{
    if (path != QByteArray("/mcp/") + m_secret.toLatin1()) {
        reply(s, 404, {});
        return;
    }
    if (method == "DELETE") {
        reply(s, 200, {});
        return;
    }
    if (method != "POST") {
        reply(s, 405, {}); // no server-initiated stream
        return;
    }
    const QJsonObject msg = QJsonDocument::fromJson(body).object();
    const QString rpc = msg.value("method").toString();
    const QJsonValue id = msg.value("id");
    if (msg.isEmpty()) {
        reply(s, 400, {});
        return;
    }
    if (!msg.contains("id")) { // notification (initialized, cancelled, …)
        reply(s, 202, {});
        return;
    }
    auto send = [&](const QJsonObject &o) {
        reply(s, 200, QJsonDocument(o).toJson(QJsonDocument::Compact));
    };
    if (rpc == QLatin1String("initialize")) {
        const QString version = msg.value("params")
                                    .toObject()
                                    .value("protocolVersion")
                                    .toString(QStringLiteral("2025-06-18"));
        send(rpcResult(id, {{"protocolVersion", version},
                            {"capabilities", QJsonObject{{"tools", QJsonObject{}}}},
                            {"serverInfo", QJsonObject{{"name", "skyrix"}, {"version", "1"}}}}));
    } else if (rpc == QLatin1String("ping")) {
        send(rpcResult(id, {}));
    } else if (rpc == QLatin1String("tools/list")) {
        const QJsonObject schema{
            {"type", "object"},
            {"properties", QJsonObject{{"tool_name", QJsonObject{{"type", "string"}}},
                                       {"input", QJsonObject{{"type", "object"}}},
                                       {"tool_use_id", QJsonObject{{"type", "string"}}}}}};
        QJsonArray tools{
            QJsonObject{{"name", "approve"},
                        {"description", "Asks the Skyrix user to allow or deny a tool call."},
                        {"inputSchema", schema}}};
        for (const ToolSpec &t : m_hostTools) {
            QJsonObject tool{
                {"name", t.name}, {"description", t.description}, {"inputSchema", t.inputSchema}};
            // Claude Code runs the calls of one response one after another unless the tool
            // says it only reads: five subagents would wait for each other. Those tools are
            // also in the prompt from the start, not behind a tool search first.
            if (t.concurrent) {
                tool.insert("annotations", QJsonObject{{"readOnlyHint", true}});
                tool.insert("_meta", QJsonObject{{"anthropic/alwaysLoad", true}});
            }
            tools.append(tool);
        }
        send(rpcResult(id, {{"tools", tools}}));
    } else if (rpc == QLatin1String("tools/call")) {
        const QJsonObject params = msg.value("params").toObject();
        const QJsonObject args = params.value("arguments").toObject();
        const QString requestId = QString::number(++m_next);
        const QString called = params.value("name").toString();
        if (!called.isEmpty() && called != QLatin1String("approve")) {
            m_toolCalls.insert(requestId, {s, id, args});
            emit toolCalled(requestId, called, args,
                            params.value("_meta")
                                .toObject()
                                .value(QLatin1String("claudecode/toolUseId"))
                                .toString());
            return;
        }
        QJsonObject input = args.value("input").toObject();
        if (input.isEmpty())
            input = args.value("tool_input").toObject();
        m_pending.insert(requestId, {s, id, input});
        emit requested(requestId, firstString(args, {"tool_name", "toolName", "name"}), input,
                       firstString(args, {"tool_use_id", "toolUseId", "tool_use_id_"}));
    } else {
        send(
            QJsonObject{{"jsonrpc", "2.0"},
                        {"id", id},
                        {"error", QJsonObject{{"code", -32601}, {"message", "Method not found"}}}});
    }
}

void PermissionBridge::respond(const QString &requestId, bool allow, const QString &message)
{
    const auto it = m_pending.find(requestId);
    if (it == m_pending.end())
        return;
    const Pending p = std::move(*it); // erased next
    m_pending.erase(it);
    QJsonObject decision{{"behavior", allow ? "allow" : "deny"}};
    if (allow) {
        // Keeps the input as it was (older CLIs needed it); skipped for very large inputs.
        const QByteArray in = QJsonDocument(p.input).toJson(QJsonDocument::Compact);
        if (in.size() < 30000)
            decision.insert("updatedInput", p.input);
    } else {
        decision.insert("message",
                        message.isEmpty() ? tr("The user denied this tool call.") : message);
    }
    const QJsonObject result{
        {"content",
         QJsonArray{QJsonObject{{"type", "text"},
                                {"text", QString::fromUtf8(QJsonDocument(decision).toJson(
                                             QJsonDocument::Compact))}}}}};
    reply(p.socket, 200, QJsonDocument(rpcResult(p.rpcId, result)).toJson(QJsonDocument::Compact));
}

void PermissionBridge::answerTool(const QString &requestId, const QString &text, bool isError,
                                  const QJsonArray &images)
{
    const auto it = m_toolCalls.find(requestId);
    if (it == m_toolCalls.end())
        return;
    const Pending p = std::move(*it);
    m_toolCalls.erase(it);
    QJsonArray content{QJsonObject{{"type", "text"}, {"text", text}}};
    // Pictures (a browser screenshot) go as MCP image content: the model sees them at once
    // instead of reading the file. Image blocks by reference carry the file; inline ones
    // their data.
    for (const auto &v : images) {
        const QJsonObject block = v.toObject();
        const QJsonObject source = block.value("source").toObject();
        QString mime = source.value("media_type").toString(QStringLiteral("image/png"));
        QByteArray data = source.value("data").toString().toLatin1();
        if (data.isEmpty()) {
            QFile f(block.value("skyrix_file").toString());
            if (f.size() > 0 && f.size() <= 8 * 1024 * 1024 && f.open(QIODevice::ReadOnly))
                data = f.readAll().toBase64();
        }
        if (!data.isEmpty())
            content.append(QJsonObject{
                {"type", "image"}, {"data", QString::fromLatin1(data)}, {"mimeType", mime}});
    }
    const QJsonObject result{{"content", content}, {"isError", isError}};
    if (p.socket)
        reply(p.socket, 200,
              QJsonDocument(rpcResult(p.rpcId, result)).toJson(QJsonDocument::Compact));
}

void PermissionBridge::denyAll(const QString &message)
{
    for (const QString &id : m_toolCalls.keys())
        answerTool(id, message, true);
    const QStringList ids = m_pending.keys();
    for (const QString &id : ids)
        respond(id, false, message);
}

} // namespace skyrix::claudecli
