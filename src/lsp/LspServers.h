#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace skyrix {

// A language server Skyrix can start for a project: the command, and which file
// extensions it serves under which LSP language id. Written like Claude Code's plugin
// `lspServers` / `.lsp.json`: {"name": {"command": …, "args": […], "env": {…},
// "extensionToLanguage": {".ts": "typescript"}}}.
struct LspServerConfig {
    QString name;
    QString command;
    QStringList args;
    QMap<QString, QString> env;
    QMap<QString, QString> extensionToLanguage; // ".py" → "python" (lower case)
    QJsonObject initializationOptions;
    QString source;      // "builtin" | "user" | "plugin:<name>"
    QString installHint; // how to get it when it is missing
};

// Parses a server map in the format above (entries without command or extensions are left
// out).
QList<LspServerConfig> parseLspServers(const QJsonObject &servers, const QString &source);
// Well-known servers (TypeScript/JavaScript, Python, C/C++, Rust, Go), then the user's file
// (~/.skyrix-code/lsp.json) and enabled plugins; a later name replaces an earlier one.
QList<LspServerConfig> lspServers(const QString &userFile);
// The server for `path` by its extension, nullptr when none serves it.
const LspServerConfig *lspServerFor(const QList<LspServerConfig> &servers, const QString &path);
QString lspLanguageId(const LspServerConfig &server, const QString &path);

} // namespace skyrix
