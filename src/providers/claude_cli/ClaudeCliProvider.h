#pragma once

#include <QDateTime>
#include <QHash>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>

#include <functional>
#include <memory>

#include "platform/ProcessTree.h"
#include "providers/IProvider.h"
#include "providers/anthropic/AnthropicDecoder.h"
#include "providers/claude_cli/PermissionBridge.h"

namespace skyrix::claudecli {

// Which signed-in account to run as (from Settings → Agent accounts).
struct AccountRef {
    QString id;
    QString executable;      // path to the official `claude`
    QProcessEnvironment env; // includes CLAUDE_CONFIG_DIR of the account
    bool signedIn = false;
    QString plan;
    QString models; // JSON array of the plan's models (CliInfo), empty = not asked yet
};

// Plan-limit report from the CLI (rate limit events): 0..1, < 0 unknown.
struct LimitReport {
    QString accountId;
    double fiveHour = -1;
    double weekly = -1;
    QDateTime fiveHourResets;
    QDateTime weeklyResets;
};

// Translates `claude -p --output-format stream-json --include-partial-messages`
// lines into Skyrix events. Partial `stream_event`s carry raw Messages API events
// (decoded by the Anthropic decoder, one per model call, block indexes made unique);
// `assistant`/`user` messages carry Claude Code's own tool calls and results;
// `result` ends the turn, unless background tasks (commands, agents) still run: then
// the CLI stays alive, is told when each one ends and answers in another model turn
// with its own `result`, all of which belong to this turn. The stored turn keeps text,
// thinking (unsigned) and each tool call with its result as a `skyrix_tool` block.
class LineDecoder {
public:
    QList<AgentEvent> consume(const QByteArray &line);
    bool finished() const { return m_finished; }
    bool failed() const { return m_failed; }
    // A `result` came while background tasks still run: the CLI goes on by itself.
    bool waiting() const { return m_waiting; }
    // At least one `result` succeeded (an exit while waiting is not a failure).
    bool succeeded() const { return m_succeeded; }
    QString stopReason() const { return m_stopReason; }
    QString sessionId() const { return m_sessionId; }
    QString errorText() const { return m_error; }
    QStringList permissionDenials() const { return m_denials; }
    QJsonArray assistantContent() const;
    Usage usage() const { return m_usage; }
    // Rate limit utilisation seen in this turn (fills only known fields).
    LimitReport limits() const { return m_limits; }
    // The plan's limit ran out in this turn (the turn fails with error type "usage_limit").
    bool limitHit() const { return m_limitHit; }
    // Claude Code's words for a used-up plan limit ("You've hit your 5-hour limit · …").
    static bool isUsageLimitText(const QString &text);

private:
    // Remembers the context a model call read (input + cache) and, when it changed, reports
    // it (ContextUpdate) so the meter follows the turn instead of waiting for its end.
    void noteContext(const QJsonObject &usage, const QString &model, QList<AgentEvent> &out);

    std::unique_ptr<anthropic::Decoder> m_call;
    int m_offset = 0; // block index offset of the current model call
    int m_maxIndex = -1;
    QJsonArray m_blocks;             // completed assistant blocks in order
    QHash<QString, int> m_toolBlock; // tool_use id → index in m_blocks
    bool m_finished = false;
    bool m_failed = false;
    bool m_waiting = false;
    bool m_succeeded = false;
    QHash<QString, QString> m_tasks; // running background task id → description
    QString m_stopReason;
    QString m_sessionId;
    QString m_error;
    QStringList m_denials;
    Usage m_usage;
    LimitReport m_limits;
    bool m_limitHit = false;
    QString m_limitText;
    qint64 m_lastContext = 0; // input + cache of the latest model call
    QString m_model;          // model of the latest model call
};

// How a turn ended, for the provider's CLI session bookkeeping.
struct Outcome {
    bool ok = false;
    bool sawOutput = false; // the CLI printed at least one line
    QString cliSession;     // as the CLI reported it (empty if it never did)
    QJsonArray content;     // stored assistant turn when ok
    bool cancelled = false; // the user stopped it
};

// The CLI process and its process tree. Outlives the stream when the turn ends
// before the CLI exits (it still saves its session), then deletes itself.
class CliProcess : public QObject {
    Q_OBJECT
public:
    explicit CliProcess(QObject *parent = nullptr) : QObject(parent) {}
    QProcess proc;
    ProcessTree tree;
    // Detach from the stream: kill after `graceMs` (0 = now), delete once exited.
    void release(int graceMs);
};

class Stream : public ProviderStream {
    Q_OBJECT
public:
    Stream(const AccountRef &account, QStringList args, QByteArray prompt, QString workingDir,
           std::function<void(const LimitReport &)> limitSink,
           std::function<void(const Outcome &)> outcomeSink, QObject *parent);
    ~Stream() override;
    void start();
    void cancel() override;
    void answerPermission(const QString &requestId, bool allow, const QString &message) override;
    // Ask mode: prompts go to the user through this bridge (owned by the stream).
    using HostToolRunner = std::function<void(const QString &, const QJsonObject &,
                                              std::function<void(const QString &, bool)>)>;
    void setBridge(PermissionBridge *bridge, HostToolRunner runHostTool = {});

private:
    void onStdout();
    void onFinished(int code);
    static void trace(const QByteArray &line);
    void finishOnce(bool ok);
    void fail(const QString &type, const QString &message);

    AccountRef m_account;
    QStringList m_args;
    QByteArray m_prompt;
    QString m_cwd;
    std::function<void(const LimitReport &)> m_limitSink;
    std::function<void(const Outcome &)> m_outcomeSink;
    CliProcess *m_cli;
    QByteArray m_buffer;
    QByteArray m_stderr;
    LineDecoder m_decoder;
    PermissionBridge *m_bridge = nullptr;
    bool m_sawOutput = false;
    bool m_done = false;
};

// Claude Pro/Max as a model source: every turn runs the unmodified official CLI,
// as the active account, in the project folder. Claude Code runs its own tools;
// Skyrix shows them like its own.
class Provider : public IProvider {
public:
    using AccountSource = std::function<AccountRef()>;
    using SessionMap = std::function<QString(const QString &key)>;                        // get
    using SessionStoreFn = std::function<void(const QString &key, const QString &value)>; // set

    QString id() const override { return QStringLiteral("claude-subscription"); }
    QString displayName() const override { return QStringLiteral("Claude plan"); }
    QList<ModelInfo> models() const override;
    bool isConfigured() const override;
    void setApiKey(const QString &) override {}
    void setModels(QList<ModelInfo>) override {}
    void setBaseUrl(const QString &) override {}
    bool runsOwnTools() const override { return true; }
    bool acceptsHostTools() const override { return true; }
    ProviderStream *stream(const ChatRequest &request, QObject *parent) override;
    bool probeContext(const QString &sessionKey, const QString &model, const QString &workingDir,
                      QObject *context, std::function<void(const QVariantMap &)> done) override;
    void testConnection(std::function<void(bool, QString)> done) override;

    void setAccountSource(AccountSource s) { m_account = std::move(s); }
    void setSessionMap(SessionMap get, SessionStoreFn set)
    {
        m_getSession = std::move(get);
        m_setSession = std::move(set);
    }
    void setLimitSink(std::function<void(const LimitReport &)> sink)
    {
        m_limitSink = std::move(sink);
    }

    static QString permissionModeFor(const QString &skyrixMode);
    static bool usesBridge(const QString &skyrixMode);
    static QString cliModel(const QString &modelId); // "sub:claude:opus" → "opus"
    // Arguments for one turn (session: resume or create).
    // `bridgeConfig`: --mcp-config file of a running PermissionBridge (Ask, Auto-edit), empty =
    // none.
    static QStringList arguments(const ChatRequest &request, const QString &cliSessionId,
                                 bool resume, const QString &bridgeConfig = {});
    // First turn in a CLI session of a conversation that already has history
    // (other model, other account): the earlier conversation as plain text.
    static QByteArray promptFor(const ChatRequest &request, bool freshSession);
    // Fingerprint of a history prefix: a CLI session is resumed only when Skyrix's
    // history is still exactly what that session saw (no rewind, no turn of
    // another model in between).
    static QString historyKey(const QJsonArray &messages, qsizetype count);
    // Copies the CLI conversation `cliSession` from one account's config folder to another's
    // (its .jsonl and the folder beside it), so the new account resumes it with everything
    // it holds: tool calls, results, the whole context. False when it is not there.
    static bool carrySession(const QString &fromConfigDir, const QString &toConfigDir,
                             const QString &cliSession);
    // Dev (--demo-usage): list the plan's models but never run a turn.
    void setTurnsDisabled(bool off) { m_turnsDisabled = off; }
    // Ask mode answers prompts through the user (MCP bridge); off = refuse and report.
    void setPromptBridgeEnabled(bool on) { m_bridgeEnabled = on; }
    // Folder of a Claude Code plugin holding Skyrix's skills for a project folder
    // (passed as --plugin-dir); empty = none.
    void setPluginDirSource(std::function<QString(const QString &workingDir)> source)
    {
        m_pluginDir = std::move(source);
    }
    // Skills Claude Code would find on its own (the project's, the account's) that are not
    // Skyrix's: refused, so only Skyrix's skills are used (the user's rule).
    void setForeignSkillsSource(
        std::function<QStringList(const QString &workingDir, const QString &configDir)> source)
    {
        m_foreignSkills = std::move(source);
    }

private:
    AccountSource m_account;
    SessionMap m_getSession;
    SessionStoreFn m_setSession;
    std::function<void(const LimitReport &)> m_limitSink;
    bool m_turnsDisabled = false;
    bool m_bridgeEnabled = true;
    std::function<QString(const QString &)> m_pluginDir;
    std::function<QStringList(const QString &, const QString &)> m_foreignSkills;
    mutable QString m_modelsKey; // plan + JSON that m_models was read from
    mutable QList<ModelInfo> m_models;
};

} // namespace skyrix::claudecli
