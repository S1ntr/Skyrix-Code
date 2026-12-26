#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>

#include <functional>

#include "providers/IProvider.h"
#include "providers/acp/PlanLimits.h"

namespace skyrix::claudecli {
class CliProcess;
class PermissionBridge;
} // namespace skyrix::claudecli

// Agent Client Protocol (agentclientprotocol.com, v1): JSON-RPC on the agent's stdin/stdout.
// Gemini CLI (`gemini --acp`), OpenCode (`opencode acp`) and Antigravity CLI (`agy acp`) speak
// it; Skyrix is the client.
namespace skyrix::acp {

// One agent that speaks ACP: how to start it and how its models are named in Skyrix.
struct AgentSpec {
    QString service;     // account service: gemini | opencode | antigravity
    QString providerId;  // gemini-subscription | opencode-subscription | …
    QString displayName; // shown as the model source
    QString prefix;      // model ids: "sub:gemini:" + the agent's model value
    QStringList args;    // arguments that start ACP mode
    // The option that points the agent at the account's folder (its settings, skills and
    // history), when it takes one instead of a variable: `agy --gemini-dir <dir>`.
    QString homeArg;
    QStringList argsFor(const QString &configDir) const;
    static AgentSpec gemini();
    static AgentSpec opencode();
    static AgentSpec antigravity();
};

struct AccountRef {
    QString id;
    QString executable;
    QProcessEnvironment env;
    bool signedIn = false;
    QString plan;      // as the account shows it: "free" = OpenCode without an account
    QString models;    // JSON array of the agent's model options, empty = not asked yet
    QString configDir; // the account's folder (the agent's home)
};

// The model selector a session reports (a config option of category "model"): its options,
// groups flattened, as [{value, name, description}]. With a thinking level option
// (category "thought_level") every model carries its values as "efforts": [value].
QJsonArray modelOptions(const QJsonArray &configOptions);
// The plan a session runs on, when the agent says (Antigravity: `_meta.antigravity.tier`,
// {id, name}): "free" for a free tier, else the tier's name; empty = not said.
QString planFrom(const QJsonObject &sessionResult);
// `plan` "free": an OpenCode account without sign-in, every model of OpenCode's own is free.
QList<ModelInfo> modelsFrom(const QJsonArray &options, const AgentSpec &spec,
                            const QString &plan = {});

// The tokens a prompt used, from its answer (`usage`, or Gemini CLI's `_meta.quota`); zeros
// when the agent does not say.
Usage usageFrom(const QJsonObject &promptResult);

// How the user's permission mode answers an agent's permission request for a tool of this
// ACP kind: "allow", "reject" or "ask" (the user decides).
QString decide(const QString &mode, const QString &kind);

// Translates `session/update` notifications of one prompt into Skyrix events: message and
// thought chunks stream as text and thinking blocks; tool calls become tool rows with their
// results (the agent runs its tools itself). Paths inside `root` show relative.
class Decoder {
public:
    explicit Decoder(QString root = {}) : m_root(std::move(root)) {}
    QList<AgentEvent> consume(const QJsonObject &update);
    // The prompt's answer: ends the turn ("end_turn", "cancelled", "refusal", …).
    QList<AgentEvent> finish(const QString &stopReason);
    bool finished() const { return m_finished; }
    bool failed() const { return m_failed; }
    QJsonArray assistantContent() const;
    // What a tool call looks like in Skyrix, also for a permission request about it.
    struct Tool {
        QString name;
        QJsonObject input;
        QString kind;
    };
    Tool tool(const QJsonObject &toolCall) const;
    Tool knownTool(const QString &toolCallId) const { return m_tools.value(toolCallId); }

private:
    QString relative(const QString &path) const;
    void closeText(QList<AgentEvent> &out);
    QString m_root;
    QString m_openKind; // "text" / "thinking" block being streamed, "" none
    int m_openIndex = -1;
    int m_nextBlock = 0;
    QJsonArray m_blocks;
    QHash<QString, int> m_toolBlock;
    QHash<QString, Tool> m_tools;
    QHash<QString, QJsonObject> m_toolState; // merged tool_call + updates
    QHash<QString, QString> m_liveOutput;    // output of a running call last reported
    bool m_started = false;
    bool m_finished = false;
    bool m_failed = false;
};

// One prompt: the agent as the account, in the project folder. The handshake, then the
// session (resumed, loaded or new), its model, the prompt; permission requests are answered
// by the mode or go to the user.
class Stream : public ProviderStream {
    Q_OBJECT
public:
    struct Setup {
        AgentSpec spec;
        AccountRef account;
        QString workingDir;
        QString model;     // the agent's model value
        QString effort;    // the agent's thinking level value, empty = its default
        QString mode;      // Skyrix permission mode
        QString sessionId; // continue this session; empty = a new one
        QString prompt;
        // Skyrix's own tools, served to the agent as the MCP server "skyrix" for this turn.
        QList<ToolSpec> hostTools;
        std::function<void(const QString &, const QJsonObject &, const QString &, HostToolReply)>
            runHostTool;
    };
    Stream(Setup setup,
           std::function<void(bool ok, const QString &sessionId, const QJsonArray &content,
                              bool sawOutput)>
               outcomeSink,
           QObject *parent);
    ~Stream() override;
    void start();
    void cancel() override;
    void answerPermission(const QString &requestId, bool allow, const QString &message) override;

private:
    void send(const QJsonObject &message);
    qint64 request(const QString &method, const QJsonObject &params);
    void onStdout();
    void onMessage(const QJsonObject &m);
    void onServerRequest(const QJsonObject &m);
    void openSession();
    void afterSession(const QJsonObject &result);
    void prompt();
    void respondPermission(const QJsonValue &rpcId, const QJsonArray &options, bool allow);
    void fail(const QString &type, const QString &message);
    void finishOnce(bool ok, const QString &stopReason);

    Setup m_setup;
    std::function<void(bool, const QString &, const QJsonArray &, bool)> m_outcomeSink;
    claudecli::CliProcess *m_cli;
    claudecli::PermissionBridge *m_bridge = nullptr;
    QJsonArray mcpServers() const;
    QProcess *m_proc;
    QByteArray m_buffer;
    QByteArray m_stderr;
    Decoder m_decoder;
    QJsonObject m_caps;    // the agent's capabilities
    QJsonObject m_session; // the session's answer (config options, modes)
    qint64 m_nextId = 1;
    qint64 m_initId = -1, m_sessionReq = -1, m_modelReq = -1, m_effortReq = -1, m_modeReq = -1,
           m_promptReq = -1;
    bool m_loading = false; // session/load replays history: not this turn's
    bool m_resumed = false;
    QString m_sessionId;
    QHash<QString, QJsonObject> m_pending; // Skyrix's id → {id, options}
    bool m_sawOutput = false;
    bool m_done = false;
};

// Asks the agent for its models without a prompt: initialize, a session in `cwd` (its
// config options carry the model selector), then the session is closed or deleted. Antigravity
// is also asked for its limits: its `/usage` command, which it answers by itself.
class InfoRequest : public QObject {
    Q_OBJECT
public:
    InfoRequest(AgentSpec spec, QString executable, QProcessEnvironment env, QString cwd,
                QObject *parent = nullptr);
    ~InfoRequest() override;
    void start();

    // After finished(): the plan the session reported (planFrom), and whether the agent
    // refused to open one for want of a sign-in.
    QString plan() const { return m_plan; }
    bool authRequired() const { return m_authRequired; }
    // …the plan's limits, when the agent tells them, and the session the probe opened.
    PlanLimits limits() const { return m_limits; }
    QString sessionId() const { return m_sessionId; }

signals:
    void finished(bool ok, const QJsonArray &models, const QString &error); // once

private:
    void send(const QJsonObject &message);
    void onReadyRead();
    void done(bool ok, const QString &error = {});
    void closeSession();
    void askUsage();

    bool m_usageAsked = false;
    QString m_usageText;
    PlanLimits m_limits;
    AgentSpec m_spec;
    QString m_executable;
    QString m_cwd;
    QProcess *m_process = new QProcess; // no parent: freed by releaseProcess()
    QTimer m_timeout;
    QByteArray m_buffer;
    QJsonObject m_caps;
    QJsonArray m_models;
    QString m_plan;
    QString m_sessionId;
    QTimer m_settle; // how long the session's list may still be corrected
    bool m_authRequired = false;
    bool m_done = false;
};

// Gemini, OpenCode or Antigravity as a model source, through its own CLI in ACP mode.
class Provider : public IProvider {
public:
    using AccountSource = std::function<AccountRef()>;
    explicit Provider(AgentSpec spec) : m_spec(std::move(spec)) {}

    QString id() const override { return m_spec.providerId; }
    QString displayName() const override { return m_spec.displayName; }
    QList<ModelInfo> models() const override;
    bool isConfigured() const override;
    void setApiKey(const QString &) override {}
    void setModels(QList<ModelInfo>) override {}
    void setBaseUrl(const QString &) override {}
    bool runsOwnTools() const override { return true; }
    bool acceptsHostTools() const override { return true; }
    ProviderStream *stream(const ChatRequest &request, QObject *parent) override;
    void testConnection(std::function<void(bool, QString)> done) override;

    void setAccountSource(AccountSource s) { m_account = std::move(s); }
    void setSessionMap(std::function<QString(const QString &)> get,
                       std::function<void(const QString &, const QString &)> set)
    {
        m_get = std::move(get);
        m_set = std::move(set);
    }
    void setTurnsDisabled(bool off) { m_turnsDisabled = off; }
    const AgentSpec &spec() const { return m_spec; }
    // Before each turn: Skyrix's skills go where the agent reads them (account, project).
    void setSkillsSync(std::function<void(const AccountRef &, const QString &workingDir)> s)
    {
        m_skillsSync = std::move(s);
    }

private:
    AgentSpec m_spec;
    AccountSource m_account;
    std::function<QString(const QString &)> m_get;
    std::function<void(const QString &, const QString &)> m_set;
    bool m_turnsDisabled = false;
    std::function<void(const AccountRef &, const QString &)> m_skillsSync;
    mutable QString m_modelsKey;
    mutable QList<ModelInfo> m_models;
};

} // namespace skyrix::acp
