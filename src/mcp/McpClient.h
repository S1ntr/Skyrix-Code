#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>

#include "mcp/McpConfig.h"
#include "mcp/McpTransport.h"

#include <functional>
#include <memory>

class QTimer;

namespace skyrix {

struct McpToolDef {
    QString name;
    QString title;
    QString description;
    QJsonObject inputSchema;
    QJsonObject annotations;
};

// A prompt the server offers (prompts/list): a slash command in the composer.
struct McpPromptDef {
    QString name;
    QString title;
    QString description;
    QStringList arguments; // in order
    QStringList required;  // the arguments it needs
};
// prompts/list result → definitions; the text of a prompts/get result (its messages' text).
QList<McpPromptDef> parseMcpPrompts(const QJsonObject &listResult);
QString mcpPromptText(const QJsonObject &getResult);
// What the user typed after the command, as the prompt's arguments: words in order, the last
// argument takes the rest.
QJsonObject mcpPromptArguments(const McpPromptDef &prompt, const QString &rest);

// A connection to one MCP server: JSON-RPC 2.0 over a transport, the initialize
// handshake, the tool list (kept current on tools/list_changed) and requests with
// timeouts. Answers the server's ping and roots/list (the project folder).
class McpClient : public QObject {
    Q_OBJECT
public:
    enum class State { Stopped, Starting, Ready, Failed };
    using Callback = std::function<void(const QJsonObject &result, const QString &error)>;

    McpClient(McpServerConfig config, QString projectRoot, QNetworkAccessManager *nam,
              QObject *parent = nullptr);
    ~McpClient() override;

    static QString protocolVersion() { return QStringLiteral("2025-06-18"); }

    const McpServerConfig &config() const { return m_config; }
    State state() const { return m_state; }
    QString error() const { return m_error; }
    QList<McpToolDef> tools() const { return m_tools; }
    QList<McpPromptDef> prompts() const { return m_prompts; }
    QString serverTitle() const { return m_serverTitle; }
    QString instructions() const { return m_instructions; }
    // A remote server answered 401 (or 403 insufficient_scope): it wants a sign-in. Its
    // WWW-Authenticate header says where; cleared on the next start.
    bool authRequired() const { return m_authStatus != 0; }
    int authStatus() const { return m_authStatus; }
    QByteArray authChallenge() const { return m_authChallenge; }
    // The OAuth access token to send to a remote server.
    void setTokenProvider(std::function<QString()> token) { m_token = std::move(token); }

    void start();
    void stop();
    // Sends a request; `done` runs exactly once (result, or an error text). Returns its id.
    qint64 request(const QString &method, const QJsonObject &params, Callback done,
                   int timeoutMs = 60000);
    // Gives up on a request: the server is told (notifications/cancelled), `done` never runs.
    void cancel(qint64 id);

signals:
    void stateChanged();
    void toolsChanged();
    void promptsChanged();

private:
    struct Pending {
        Callback done;
        QTimer *timer = nullptr;
    };
    void connectTransport(bool legacySse);
    void onMessage(const QJsonObject &m);
    void onFailed(const QString &error, int httpStatus);
    void handshake();
    void fetchTools(const QString &cursor, QList<McpToolDef> sofar);
    void fetchPrompts(const QString &cursor, QList<McpPromptDef> sofar);
    void notify(const QString &method, const QJsonObject &params = {});
    void setState(State s, const QString &error = {});
    void failAll(const QString &error);

    McpServerConfig m_config;
    QString m_root;
    std::function<QString()> m_token;
    int m_authStatus = 0;
    QByteArray m_authChallenge;
    QPointer<QNetworkAccessManager> m_nam;
    std::unique_ptr<McpTransport> m_transport;
    bool m_legacyTried = false;
    State m_state = State::Stopped;
    QString m_error;
    QList<McpToolDef> m_tools;
    QList<McpPromptDef> m_prompts;
    QString m_serverTitle;
    QString m_instructions;
    QHash<qint64, Pending> m_pending;
    qint64 m_next = 1;
    int m_toolsFetch = 0;      // the latest tools/list round; older answers are dropped
    int m_promptsFetch = 0;    // the same for prompts/list
    bool m_hasPrompts = false; // the server offers prompts (initialize capabilities)
};

} // namespace skyrix
