#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVariantList>

#include "mcp/McpClient.h"
#include "tools/Tool.h"

#include <functional>
#include <memory>
#include <vector>

namespace skyrix {

class McpOAuth;

// "mcp__<server>__<tool>", reduced to what model APIs accept ([A-Za-z0-9_-], ≤ 64).
QString mcpToolName(const QString &server, const QString &tool);
// Transcript label for a stored call when the server is gone: "server · tool".
QString mcpCallTitle(const QString &toolName);
// A picture in a tools/call result, as the server sent it (decoded from base64).
struct McpImage {
    QString mediaType;
    QByteArray data;
};
// What the model gets from a tools/call result: the text parts; audio and links as short
// notes; structuredContent when there is nothing else. Pictures (image content, image
// resources) go to `images` when it is given (at most kMaxMcpImages, each with a short
// note in the text); without it, or past that, they are notes too.
constexpr int kMaxMcpImages = 6;
ToolResult mcpToolResult(const QJsonObject &result, QList<McpImage> *images = nullptr);
// Stores the pictures like attachments (scaled, under `storeDir`) and returns their image
// blocks by reference, for ToolResult::images; one that cannot be read is left out and
// counted in `failed`. Slow (decoding, scaling): off the UI thread.
QJsonArray storeMcpImages(const QList<McpImage> &images, const QString &storeDir,
                          int *failed = nullptr);

// One server's tool, offered to the native agent.
class McpTool : public ITool {
public:
    McpTool(McpClient *client, McpToolDef def, QString exposedName);
    QString name() const override { return m_name; }
    QString description() const override;
    QJsonObject inputSchema() const override;
    // Annotations are hints from the server, not guarantees: every call asks (Execute).
    ToolKind kind() const override { return ToolKind::Execute; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("plug"); }
    QString preview(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    QString serverName() const;

    // Where pictures the tool returns are stored; none: they reach the model as notes.
    void setImageDir(const QString &dir) { m_imageDir = dir; }

private:
    QPointer<McpClient> m_client;
    McpToolDef m_def;
    QString m_name;
    QString m_imageDir;
};

// The MCP servers of each open project (the user's servers plus the project's
// `.mcp.json`). Servers from a project's file run only once the user approved that
// exact entry (a cloned repository must not start programs by itself); the user's
// own servers start right away. Nothing here blocks the UI thread.
class McpHost : public QObject {
    Q_OBJECT
public:
    // Approval storage: get/set an app setting (a JSON text).
    using GetSetting = std::function<QString(const QString &key)>;
    using SetSetting = std::function<void(const QString &key, const QString &value)>;

    McpHost(QNetworkAccessManager *nam, QString userConfigPath, GetSetting get, SetSetting set,
            QObject *parent = nullptr);
    ~McpHost() override;

    QString userConfigPath() const { return m_userConfig; }
    // The file a scope's servers live in: "user" or "project" (the project's .mcp.json).
    QString configPath(const QString &root, const QString &scope) const;
    void setUserConfigPath(const QString &path) { m_userConfig = path; }
    // Dev/demo only: a file whose servers count as every project's own (need approval).
    void setDemoProjectConfig(const QString &path) { m_demoProject = path; }
    // Where pictures the tools return are stored (the attachments folder).
    void setImageDir(const QString &dir) { m_imageDir = dir; }
    // Sign-in for remote servers that ask for it (OAuth); none: they just fail with 401.
    void setOAuth(McpOAuth *oauth) { m_oauth = oauth; }
    // Reads the configuration of `root` again and starts what may run and is not running.
    void ensure(const QString &root);
    // Tools of the running servers of `root`.
    QList<ToolSpec> specs(const QString &root) const;
    ITool *find(const QString &root, const QString &name) const;
    // Instructions the servers gave at initialize, for the system prompt.
    QString instructions(const QString &root) const;
    // A running server's connection (resources, prompts), null when it is not ready.
    McpClient *client(const QString &root, const QString &name) const;

    // For the UI: [{name, scope, transport, summary, state: pending | starting | ready |
    // failed | denied | disabled | stopped | auth (needs a sign-in) | authorizing (waiting
    // for the browser), error, tools: [name], toolCount, signedIn, authUrl}], and config
    // file errors.
    QVariantList servers(const QString &root) const;
    QStringList configErrors(const QString &root) const;
    int pendingApprovals(const QString &root) const;
    void approve(const QString &root, const QString &name);
    void deny(const QString &root, const QString &name);
    void restart(const QString &root, const QString &name);
    // Opens the browser to sign in to a remote server, then connects again.
    void signIn(const QString &root, const QString &name);
    void cancelSignIn(const QString &root, const QString &name);
    // Forgets the server's tokens (it asks for a sign-in on the next connect).
    void signOut(const QString &root, const QString &name);
    void stopAll();

signals:
    void changed(const QString &root);

private:
    struct Server {
        McpServerConfig config;
        std::unique_ptr<McpClient> client;
        std::vector<std::unique_ptr<McpTool>> tools;
        bool denied = false;
        int restarts = 0;          // crashes in a row; restarts back off and stop after a few
        bool refreshTried = false; // one token refresh per failed connect, then a sign-in
        QString authError;         // the last sign-in failed
    };
    struct Project {
        std::vector<std::unique_ptr<Server>> servers;
        QStringList errors;
    };
    bool trusted(const QString &root, const McpServerConfig &c) const;
    QString decision(const QString &root, const McpServerConfig &c) const; // "", "allow", "deny"
    void remember(const QString &root, const McpServerConfig &c, const QString &decision);
    void startServer(const QString &root, Server &s);
    bool usesOAuth(const McpServerConfig &c) const;
    void rebuildTools(Server &s);
    Server *server(const QString &root, const QString &name) const;

    QPointer<QNetworkAccessManager> m_nam;
    QString m_userConfig;
    QString m_demoProject;
    QString m_imageDir;
    McpOAuth *m_oauth = nullptr;
    GetSetting m_get;
    SetSetting m_set;
    QHash<QString, std::shared_ptr<Project>> m_projects;
};

} // namespace skyrix
