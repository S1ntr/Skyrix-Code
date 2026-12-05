#pragma once

#include <QObject>
#include <QVariantList>

#include <functional>

namespace skyrix {

class McpHost;

// QML `Mcp`: the MCP servers of the current project, approvals and restarts.
class McpController : public QObject {
    Q_OBJECT
    // [{name, scope, transport, summary, state, error, tools, toolCount}]
    Q_PROPERTY(QVariantList servers READ servers NOTIFY changed)
    Q_PROPERTY(int pendingCount READ pendingCount NOTIFY changed)
    Q_PROPERTY(QStringList configErrors READ configErrors NOTIFY changed)
    Q_PROPERTY(QString userConfigPath READ userConfigPath CONSTANT)
    // The open project's .mcp.json (empty without a project).
    Q_PROPERTY(QString projectConfigPath READ projectConfigPath NOTIFY changed)

public:
    McpController(McpHost *host, std::function<QString()> currentRoot, QObject *parent = nullptr);

    QVariantList servers() const;
    int pendingCount() const;
    QStringList configErrors() const;
    QString userConfigPath() const;

    Q_INVOKABLE void approve(const QString &name);
    Q_INVOKABLE void deny(const QString &name);
    Q_INVOKABLE void restart(const QString &name);
    // Remote servers that need a sign-in (state "auth"): opens the browser; while it waits
    // (state "authorizing") the sign-in can be cancelled. signOut forgets the tokens.
    Q_INVOKABLE void signIn(const QString &name);
    Q_INVOKABLE void cancelSignIn(const QString &name);
    Q_INVOKABLE void signOut(const QString &name);
    // Opens the project's .mcp.json ("project") or the user's file ("user") in the
    // system editor, creating it with an empty server list first.
    Q_INVOKABLE void openConfig(const QString &scope);

    // Settings → MCP. A server as the form edits it: {name, scope, type: stdio | http | sse,
    // command, args (one per line), env ("KEY=value" lines), url, headers ("Name: value"
    // lines), disabled}. Values are as written (${VAR} not expanded).
    Q_INVOKABLE QVariantMap entry(const QString &scope, const QString &name) const;
    // Saves the form (`oldName` empty = a new server); returns an error, empty on success.
    // A project server the user writes here counts as approved.
    Q_INVOKABLE QString save(const QString &scope, const QString &oldName, const QVariantMap &form);
    Q_INVOKABLE QString remove(const QString &scope, const QString &name);
    Q_INVOKABLE QString setDisabled(const QString &scope, const QString &name, bool disabled);
    QString projectConfigPath() const;

    // The current project changed (SessionManager::currentChanged).
    void refresh() { emit changed(); }
    // The configuration changed outside the files (a plugin came or went): read it again.
    void reload();

signals:
    void changed();

private:
    McpHost *m_host;
    std::function<QString()> m_root;
};

} // namespace skyrix
