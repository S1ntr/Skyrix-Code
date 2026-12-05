#include "mcp/McpDemoServer.h"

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
    std::string line;
    while (std::getline(std::cin, line)) {
        const QJsonObject m = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
        const QString method = m.value("method").toString();
        const QJsonValue id = m.value("id");
        if (id.isUndefined() || id.isNull())
            continue; // notifications
        if (method == QLatin1String("initialize")) {
            reply(id, {{"protocolVersion", m.value("params").toObject().value("protocolVersion")},
                       {"capabilities",
                        QJsonObject{{"tools", QJsonObject()}, {"resources", QJsonObject()}}},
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

} // namespace skyrix
