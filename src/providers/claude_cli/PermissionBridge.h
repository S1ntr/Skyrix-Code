#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTcpServer>

#include "providers/ProviderTypes.h"

class QTcpSocket;

namespace skyrix::claudecli {

// Answers Claude Code's permission prompts in `-p` runs (Ask mode) through the user:
// a minimal MCP server (Streamable HTTP, JSON responses) on 127.0.0.1 with one tool,
// `approve`, passed as `--permission-prompt-tool mcp__skyrix__approve`. Each turn gets
// its own server and a secret URL path. A call stays open until respond(); every call
// still open when the turn ends is denied, so the CLI never waits forever.
class PermissionBridge : public QObject {
    Q_OBJECT
public:
    explicit PermissionBridge(QObject *parent = nullptr);
    ~PermissionBridge() override;

    bool listen();
    QString url() const; // valid after listen()
    // The MCP config (JSON) naming this server.
    QString mcpConfig() const;
    // Writes mcpConfig() to an owner-only file for --mcp-config (the secret URL stays off
    // the command line); removed with the bridge. Returns its path, empty on failure.
    QString writeConfigFile();
    QString configFile() const { return m_configFile; }
    static QString toolName() { return QStringLiteral("mcp__skyrix__approve"); }
    // Skyrix tools served next to `approve` (a call comes as toolCalled, answered with
    // answerTool). Claude Code names them mcp__skyrix__<name>.
    void setHostTools(const QList<ToolSpec> &tools) { m_hostTools = tools; }
    static QString hostToolName(const QString &name)
    {
        return QStringLiteral("mcp__skyrix__") + name;
    }
    void answerTool(const QString &requestId, const QString &text, bool isError,
                    const QJsonArray &images = {});

    void respond(const QString &requestId, bool allow, const QString &message = {});
    void denyAll(const QString &message);
    int pendingCount() const { return int(m_pending.size()); }

signals:
    // toolName/input as Claude Code reports them (read defensively: field names are
    // not documented); toolUseId may be empty.
    void requested(const QString &requestId, const QString &toolName, const QJsonObject &input,
                   const QString &toolUseId);
    // toolUseId: Claude Code's id of the call (its row in the transcript); may be empty.
    void toolCalled(const QString &requestId, const QString &name, const QJsonObject &input,
                    const QString &toolUseId);

private:
    struct Pending {
        QPointer<QTcpSocket> socket;
        QJsonValue rpcId;
        QJsonObject input;
    };
    void onConnection();
    void onReadyRead(QTcpSocket *s);
    void handle(QTcpSocket *s, const QByteArray &method, const QByteArray &path,
                const QByteArray &body);
    QJsonObject rpcResult(const QJsonValue &id, const QJsonObject &result) const;
    static void reply(QTcpSocket *s, int status, const QByteArray &body,
                      const QByteArray &contentType = "application/json");

    QTcpServer m_server;
    QString m_secret;
    QString m_configFile;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QHash<QString, Pending> m_pending;
    QHash<QString, Pending> m_toolCalls; // host tool calls waiting for answerTool()
    QList<ToolSpec> m_hostTools;
    int m_next = 0;
};

} // namespace skyrix::claudecli
