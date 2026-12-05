#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace skyrix {

// One MCP server as `.mcp.json` describes it (the format Claude Code uses):
//   {"mcpServers": {"name": {"command": "npx", "args": [...], "env": {...}},
//                   "remote": {"type": "http", "url": "https://…", "headers": {...}}}}
// "${VAR}" and "${VAR:-default}" are expanded in command, args, env, url and headers.
struct McpServerConfig {
    enum class Transport { Stdio, Http, Sse };

    QString name;
    QString scope; // "project" (the repository's .mcp.json) or "user"
    Transport transport = Transport::Stdio;
    QString command;
    QStringList args;
    QMap<QString, QString> env;
    QString cwd; // empty = the project folder
    QString url;
    QMap<QString, QString> headers;
    QString error; // the entry cannot be used (shown with the server)

    // Changes whenever anything that decides what runs changes: approvals are bound to it.
    QString fingerprint() const;
    // "npx -y @scope/server" or the URL, for the approval prompt.
    QString summary() const;
};

using EnvLookup = std::function<std::optional<QString>(const QString &name)>;

// Parses one config file. A file that is not valid JSON gives `fileError` and no servers;
// a bad entry is kept with its `error` so the user sees why it does not start.
QList<McpServerConfig> parseMcpConfig(const QByteArray &json, const QString &scope,
                                      const EnvLookup &env, QString *fileError = nullptr);

// The servers for a project: the user's file first, then the project's `.mcp.json`
// (a project entry replaces a user entry of the same name). Errors of the files
// ("path: message") go to `errors`.
QList<McpServerConfig> loadMcpServers(const QString &projectRoot, const QString &userConfigPath,
                                      QStringList *errors = nullptr, const EnvLookup &env = {});

} // namespace skyrix
