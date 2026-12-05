#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace skyrix {

// What `.mcp.json` may say about signing in to a remote server (Claude Code's "oauth"
// object): {"clientId": …, "callbackPort": 8080, "authServerMetadataUrl": …, "scopes": "a b"}.
struct McpOAuthOptions {
    QString clientId;              // a client registered in advance; empty = register itself
    int callbackPort = 0;          // fixed redirect port; 0 = any free port
    QString authServerMetadataUrl; // skips discovery
    QString scopes;                // space separated; empty = what the server asks for
};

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
    McpOAuthOptions oauth;
    QString error;         // the entry cannot be used (shown with the server)
    bool disabled = false; // "disabled": true – kept in the file, not started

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

// The user's servers for an official CLI that reads only the project's .mcp.json itself
// (Claude Code's --mcp-config): {"mcpServers": {...}} with ${VAR} expanded, without servers
// that are switched off, broken or replaced by a project entry of the same name. Empty when
// none is left.
QJsonObject userMcpServersForCli(const QList<McpServerConfig> &servers);

// Editing a config file (the raw entries, ${VAR} not expanded). Everything else in the
// file is kept. The write functions return an error text, empty on success.
QJsonObject readMcpEntry(const QString &path, const QString &name);
QString writeMcpEntry(const QString &path, const QString &oldName, const QString &name,
                      const QJsonObject &entry);
QString removeMcpEntry(const QString &path, const QString &name);

} // namespace skyrix
