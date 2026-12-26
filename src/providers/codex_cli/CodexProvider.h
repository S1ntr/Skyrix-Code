#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>

#include <functional>

#include "providers/IProvider.h"

namespace skyrix::claudecli {
class CliProcess;
class PermissionBridge;
} // namespace skyrix::claudecli

namespace skyrix::codexcli {

// Which signed-in ChatGPT account runs the turn (Settings → Subscriptions).
struct AccountRef {
    QString id;
    QString executable;      // the official `codex`
    QProcessEnvironment env; // CODEX_HOME of the account
    bool signedIn = false;
    QString plan;
    QString models; // JSON array from `model/list`, empty = not asked yet
};

struct LimitReport {
    QString accountId;
    double fiveHour = -1;
    double weekly = -1;
    QDateTime fiveHourResets;
    QDateTime weeklyResets;
};

// Translates `codex app-server` notifications of one turn into Skyrix events: agent
// messages and reasoning stream as text and thinking blocks; commands, file changes, MCP
// calls and web searches become tool rows with their results (Codex runs them itself). The
// stored turn keeps text, thinking and each tool as a `skyrix_tool` block.
class EventDecoder {
public:
    QList<AgentEvent> consume(const QJsonObject &message);
    bool finished() const { return m_finished; }
    bool failed() const { return m_failed; }
    QString turnId() const { return m_turnId; }
    QString errorText() const { return m_error; }
    QJsonArray assistantContent() const;
    Usage usage() const { return m_usage; }
    LimitReport limits() const { return m_limits; }

    // How Codex's items show in Skyrix: a tool name Skyrix labels, and its input.
    static QString toolName(const QJsonObject &item);
    static QJsonObject toolInput(const QJsonObject &item);
    static QString toolOutput(const QJsonObject &item, bool *isError);

private:
    int blockFor(const QString &itemId, const QString &kind, QList<AgentEvent> &out);
    QHash<QString, int> m_blockOf;  // item id → block index (text and thinking)
    QHash<int, QJsonObject> m_text; // block index → stored block while it streams
    QJsonArray m_blocks;            // completed blocks in order
    QHash<QString, int> m_toolBlock;
    int m_nextBlock = 0;
    bool m_started = false;
    bool m_finished = false;
    bool m_failed = false;
    QString m_turnId;
    QString m_error;
    bool m_usageLimit = false; // the plan's limit ran out ("usageLimitExceeded")
    QString m_model;
    Usage m_usage;
    QString m_threadId;                   // the turn's thread
    QHash<QString, QJsonObject> m_totals; // thread → its token totals last told
    LimitReport m_limits;
};

// One turn: `codex app-server` as the account, in the project folder. The handshake,
// then thread/start (or thread/resume of the session's thread) and turn/start; Codex's
// approval requests go to the user (PermissionRequest with the request id as toolId).
class Stream : public ProviderStream {
    Q_OBJECT
public:
    struct Setup {
        AccountRef account;
        QString workingDir;
        QString model;        // Codex's model id
        QString effort;       // empty = the model's default
        QString mode;         // Skyrix permission mode
        QString threadId;     // resume this thread; empty = a new one
        QString prompt;       // the user's message (with earlier history on a new thread)
        QString instructions; // developer instructions (Skyrix's extra context)
        // Skyrix's own tools, served to Codex as the MCP server "skyrix" for this turn.
        QString skillsRoot; // Skyrix's skills for this turn (a Codex extra skills root)
        QList<ToolSpec> hostTools;
        std::function<void(const QString &, const QJsonObject &, const QString &, HostToolReply)>
            runHostTool;
    };
    Stream(Setup setup, std::function<void(const LimitReport &)> limitSink,
           std::function<void(bool ok, const QString &threadId, const QJsonArray &content,
                              bool sawOutput)>
               outcomeSink,
           QObject *parent);
    ~Stream() override;
    void start();
    QString accountId() const override { return m_setup.account.id; }
    void cancel() override;
    void answerPermission(const QString &requestId, bool allow, const QString &message) override;

    // Codex's approval policy and sandbox for a Skyrix permission mode.
    static QString approvalPolicyFor(const QString &mode);
    static QString sandboxFor(const QString &mode);

private:
    void send(const QJsonObject &message);
    qint64 request(const QString &method, const QJsonObject &params);
    void onStdout();
    void onMessage(const QJsonObject &m);
    void onServerRequest(const QJsonObject &m);
    void startTurn();
    void fail(const QString &type, const QString &message);
    void finishOnce(bool ok);

    Setup m_setup;
    std::function<void(const LimitReport &)> m_limitSink;
    std::function<void(bool, const QString &, const QJsonArray &, bool)> m_outcomeSink;
    claudecli::CliProcess *m_cli; // the app-server (outlives the stream for a moment)
    claudecli::PermissionBridge *m_bridge = nullptr;
    QProcess *m_proc;
    QByteArray m_buffer;
    QByteArray m_stderr;
    EventDecoder m_decoder;
    qint64 m_nextId = 1;
    qint64 m_initId = -1, m_threadReq = -1, m_turnReq = -1, m_skillsReq = -1;
    QSet<qint64> m_skillWrites; // switching other skills off before the thread starts
    void openThread();
    QString m_threadId;
    // Approval requests waiting for the user: Skyrix's id → {JSON-RPC id, method}.
    QHash<QString, QJsonObject> m_pending;
    bool m_sawOutput = false;
    bool m_done = false;
};

// ChatGPT (Codex) plans as a model source: every turn runs the unmodified official
// `codex app-server`. Codex runs its own tools; Skyrix shows them like its own.
class Provider : public IProvider {
public:
    using AccountSource = std::function<AccountRef()>;
    using SessionGet = std::function<QString(const QString &key)>;
    using SessionSet = std::function<void(const QString &key, const QString &value)>;

    QString id() const override { return QStringLiteral("codex-subscription"); }
    QString displayName() const override { return QStringLiteral("ChatGPT plan"); }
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
    void setSessionMap(SessionGet get, SessionSet set)
    {
        m_get = std::move(get);
        m_set = std::move(set);
    }
    void setLimitSink(std::function<void(const LimitReport &)> sink)
    {
        m_limitSink = std::move(sink);
    }
    // Dev (--demo-usage): list the models, never run a turn.
    void setTurnsDisabled(bool off) { m_turnsDisabled = off; }
    // A folder with Skyrix's skills for a project folder, empty = none.
    void setSkillsSource(std::function<QString(const QString &workingDir)> s)
    {
        m_skills = std::move(s);
    }

    // "sub:codex:gpt-6.2-sol" → "gpt-6.2-sol".
    static QString cliModel(const QString &modelId);
    // `model/list` data → Skyrix models (hidden ones left out).
    static QList<ModelInfo> modelsFrom(const QJsonArray &data);

private:
    AccountSource m_account;
    SessionGet m_get;
    SessionSet m_set;
    std::function<void(const LimitReport &)> m_limitSink;
    bool m_turnsDisabled = false;
    std::function<QString(const QString &)> m_skills;
    mutable QString m_modelsKey;
    mutable QList<ModelInfo> m_models;
};

} // namespace skyrix::codexcli
