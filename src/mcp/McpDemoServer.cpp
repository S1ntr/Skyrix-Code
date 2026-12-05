#include "mcp/McpDemoServer.h"

#include <QTcpServer>
#include <QTcpSocket>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>
#include <iostream>
#include <string>

namespace skyrix {

namespace {

void reply(const QJsonValue &id, const QJsonObject &result)
{
    const QByteArray out =
        QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}})
            .toJson(QJsonDocument::Compact);
    std::cout << out.constData() << '\n' << std::flush;
}

QJsonObject textResult(const QString &text, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}},
            {"isError", error}};
}

} // namespace

int runDemoMcpServer()
{
    std::cerr << "demo MCP server ready" << std::endl; // stderr is the log
    bool morePrompts = false; // "demo/addPrompt" adds one and says the list changed
    std::string line;
    while (std::getline(std::cin, line)) {
        const QJsonObject m = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
        const QString method = m.value("method").toString();
        const QJsonValue id = m.value("id");
        if (id.isUndefined() || id.isNull())
            continue; // notifications
        if (method == QLatin1String("initialize")) {
            reply(id,
                  {{"protocolVersion", m.value("params").toObject().value("protocolVersion")},
                   {"capabilities", QJsonObject{{"tools", QJsonObject()},
                                                {"resources", QJsonObject()},
                                                {"prompts", QJsonObject{{"listChanged", true}}}}},
                   {"serverInfo", QJsonObject{{"name", "skyrix-demo"}, {"version", "1.0"}}},
                   {"instructions", "Use echo to repeat text."}});
        } else if (method == QLatin1String("tools/list")) {
            const QJsonObject text{
                {"type", "object"},
                {"properties", QJsonObject{{"text", QJsonObject{{"type", "string"}}}}},
                {"required", QJsonArray{"text"}}};
            reply(id,
                  {{"tools",
                    QJsonArray{QJsonObject{{"name", "echo"},
                                           {"description", "Returns the text it gets."},
                                           {"inputSchema", text}},
                               QJsonObject{{"name", "fail"},
                                           {"description", "Always fails."},
                                           {"inputSchema", QJsonObject{{"type", "object"}}}},
                               QJsonObject{{"name", "crash"},
                                           {"description", "Ends the server."},
                                           {"inputSchema", QJsonObject{{"type", "object"}}}}}}});
        } else if (method == QLatin1String("prompts/list")) {
            // Two pages: the second one only when asked for with the cursor.
            const bool second =
                m.value("params").toObject().value("cursor").toString() == QLatin1String("p2");
            QJsonArray prompts;
            if (!second) {
                prompts.append(QJsonObject{{"name", "greet"}, {"description", "Says hello"}});
            } else {
                prompts.append(QJsonObject{
                    {"name", "review"},
                    {"description", "Reviews a file"},
                    {"arguments", QJsonArray{QJsonObject{{"name", "path"}, {"required", true}}}}});
                if (morePrompts)
                    prompts.append(QJsonObject{{"name", "summarize"}, {"description", "Sums up"}});
            }
            QJsonObject result{{"prompts", prompts}};
            if (!second)
                result.insert("nextCursor", "p2");
            reply(id, result);
        } else if (method == QLatin1String("prompts/get")) {
            const QString name = m.value("params").toObject().value("name").toString();
            reply(id,
                  {{"messages",
                    QJsonArray{QJsonObject{
                        {"role", "user"},
                        {"content", QJsonObject{{"type", "text"}, {"text", "Prompt " + name}}}}}}});
        } else if (method == QLatin1String("demo/addPrompt")) {
            morePrompts = true;
            reply(id, {});
            std::cout << QJsonDocument(
                             QJsonObject{{"jsonrpc", "2.0"},
                                         {"method", "notifications/prompts/list_changed"}})
                             .toJson(QJsonDocument::Compact)
                             .constData()
                      << '\n'
                      << std::flush;
        } else if (method == QLatin1String("resources/list")) {
            reply(id, {{"resources", QJsonArray{QJsonObject{{"uri", "demo://readme"},
                                                            {"name", "Readme"},
                                                            {"description", "About the demo"}}}}});
        } else if (method == QLatin1String("resources/read")) {
            const QString uri = m.value("params").toObject().value("uri").toString();
            reply(id, {{"contents",
                        QJsonArray{QJsonObject{{"uri", uri},
                                               {"mimeType", "text/plain"},
                                               {"text", "Demo server, resource " + uri}}}}});
        } else if (method == QLatin1String("tools/call")) {
            const QJsonObject p = m.value("params").toObject();
            const QString tool = p.value("name").toString();
            if (tool == QLatin1String("echo"))
                reply(id, textResult(p.value("arguments").toObject().value("text").toString()));
            else if (tool == QLatin1String("fail"))
                reply(id, textResult(QStringLiteral("it failed"), true));
            else if (tool == QLatin1String("crash"))
                return 3;
            else
                std::cout << QJsonDocument(
                                 QJsonObject{{"jsonrpc", "2.0"},
                                             {"id", id},
                                             {"error", QJsonObject{{"code", -32602},
                                                                   {"message", "Unknown tool"}}}})
                                 .toJson(QJsonDocument::Compact)
                                 .constData()
                          << '\n'
                          << std::flush;
        } else {
            reply(id, {}); // ping and anything else
        }
    }
    return 0;
}

quint16 startDemoAuthServer(QObject *parent)
{
    auto *server = new QTcpServer(parent);
    if (!server->listen(QHostAddress::LocalHost, 0))
        return 0;
    QObject::connect(server, &QTcpServer::newConnection, server, [server] {
        while (QTcpSocket *s = server->nextPendingConnection()) {
            QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            QObject::connect(s, &QTcpSocket::readyRead, s, [s] {
                s->readAll();
                s->write("HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: Bearer "
                         "resource_metadata=\"http://127.0.0.1/.well-known/"
                         "oauth-protected-resource\"\r\nContent-Length: 0\r\n"
                         "Connection: close\r\n\r\n");
                s->disconnectFromHost();
            });
        }
    });
    return server->serverPort();
}

} // namespace skyrix
