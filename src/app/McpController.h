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

public:
    McpController(McpHost *host, std::function<QString()> currentRoot, QObject *parent = nullptr);

    QVariantList servers() const;
    int pendingCount() const;
    QStringList configErrors() const;
    QString userConfigPath() const;

    Q_INVOKABLE void approve(const QString &name);
    Q_INVOKABLE void deny(const QString &name);
    Q_INVOKABLE void restart(const QString &name);
    // Opens the project's .mcp.json ("project") or the user's file ("user") in the
    // system editor, creating it with an empty server list first.
    Q_INVOKABLE void openConfig(const QString &scope);

    // The current project changed (SessionManager::currentChanged).
    void refresh() { emit changed(); }

signals:
    void changed();

private:
    McpHost *m_host;
    std::function<QString()> m_root;
};

} // namespace skyrix
