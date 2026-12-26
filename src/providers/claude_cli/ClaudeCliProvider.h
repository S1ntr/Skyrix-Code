#pragma once

#include <QDateTime>
#include <QHash>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QUuid>

#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "core/ModelReleases.h"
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
    // Background tasks still running (id → description), carried from one turn to the
    // next in the same CLI process.
    QHash<QString, QString> tasks() const { return m_tasks; }
    void setTasks(const QHash<QString, QString> &tasks) { m_tasks = tasks; }
    // A turn sent to a CLI process that is already running (it kept background tasks):
    // what it prints before echoing the message `uuid` (the end of the turn before) is
    // not this turn's, except news about the tasks.
    void expectReplay(const QString &uuid)
    {
        m_own = uuid;
        m_replay = uuid;
        m_begun = false;
    }
    // This turn's message in a process started for it. A conversation resumed after its
    // background tasks were cut off first tells the agent about them, with a `result` of its
    // own: that one is not the end of this turn.
    void setOwnMessage(const QString &uuid) { m_own = uuid; }
    // The CLI has taken this turn's message (its conversation holds it from here on).
    bool taken() const { return m_taken; }
    // A message sent into the running turn (see ProviderStream::steer). Its echo cuts the
    // turn: what was answered before it, the message, what follows.
    void expectSteer(const QString &uuid, const QJsonArray &content)
    {
        m_steers.append({uuid, content});
    }
    bool steersPending() const { return !m_steers.isEmpty(); }
    // Messages of this turn before the part still being answered: [{role, content}].
    QJsonArray earlier() const { return m_earlier; }
    // A command started in the foreground since the last call (the turn waits for it).
    bool takeForegroundStarted() { return std::exchange(m_foregroundStarted, false); }
    // A result read after the echo but before this turn began (no `system/init` yet): the
    // CLI may echo a message on receipt, before it prints the end of the turn it stopped.
    // Held until the turn begins (then dropped) or the caller gives up waiting (released).
    bool holdingResult() const { return !m_heldResult.isEmpty(); }
    QList<AgentEvent> releaseHeldResult();
    QJsonArray assistantContent() const;
    Usage usage() const { return m_usage; }
    // The model calls (CallUsage) read since the last call: every one the CLI made, also of
    // subagents, of a turn that is stopped or fails, and what a process that was already
    // running still prints of the turn before (`result` tells only the last answer's).
    QList<AgentEvent> takeCalls() { return std::exchange(m_calls, {}); }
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

    // Counts the model call a line tells about (see takeCalls).
    void noteCall(const QJsonObject &line);
    QList<AgentEvent> m_calls;
    QHash<QString, Usage> m_callUsage;    // message id → its figures so far
    QHash<QString, AgentEvent> m_running; // the call being streamed, per subagent ("" = main)

    // Whether a line says which messages it answers, and this turn's is one of them.
    bool namesOwn(const QJsonObject &line) const;

    QString m_own; // uuid of this turn's message
    bool m_taken = false;
    bool m_notified = false; // told about a background task before this turn's message
    QList<std::pair<QString, QJsonArray>> m_steers; // sent into the turn, not echoed yet
    QJsonArray m_earlier;
    bool m_foregroundStarted = false;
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
    QString m_replay;                // the turn's message not echoed yet (see expectReplay)
    bool m_begun = true;             // after the echo: this turn's `system/init` was read
    QByteArray m_heldResult;         // see holdingResult()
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
    // The CLI's conversation holds the turn's message (else it stands where it stood).
    bool taken = false;
    // The turn's messages before `content`, when the user wrote into it: [{role, content}].
    QJsonArray earlier;
};

// The CLI process and its process tree. Outlives the stream when the turn ends
// before the CLI exits (it still saves its session), then deletes itself.
// Its input stays open during a turn (stream-json): while background tasks it started
// still run, the session's next turn goes to the same process, so they keep running.
// What the process was started with (the permission bridge, temporary files) lives
// with it.
class CliProcess : public QObject {
    Q_OBJECT
public:
    explicit CliProcess(QObject *parent = nullptr) : QObject(parent) {}
    QProcess proc;
    ProcessTree tree;
    PermissionBridge *bridge = nullptr; // child; null = none
    QString cliSession;                 // the CLI conversation it runs
    QString model;                      // as passed to the CLI (--model / set_model)
    QString permissionMode;             // likewise
    QHash<QString, QString> tasks;      // background tasks running when it was kept
    bool running() const { return proc.state() != QProcess::NotRunning; }
    // One stream-json line to the CLI.
    void writeLine(const QJsonObject &message);
    // A control request (interrupt, set_model, stop_task…): {"subtype": …, …}.
    void control(const QJsonObject &request);
    // Detach from the stream: kill after `graceMs` (0 = now; < 0 = never: close its input
    // and let it end by itself), delete once exited.
    void release(int graceMs);
    // Nobody continues this process (the session went on elsewhere): its background tasks run
    // to their end, then it is ended. The agent itself does nothing more in it. `ended` is
    // told about each task: its id, whether it failed, the CLI's summary.
    void finishTasks(std::function<void(const QString &, bool, const QString &)> ended);
};

class Stream : public ProviderStream {
    Q_OBJECT
public:
    // `cli`: a process kept from the session's turn before (its background tasks still
    // run); null = start one with `args`.
    Stream(const AccountRef &account, QStringList args, QByteArray prompt, QString workingDir,
           std::function<void(const LimitReport &)> limitSink,
           std::function<void(const Outcome &)> outcomeSink, QObject *parent,
           CliProcess *cli = nullptr);
    ~Stream() override;
    void start();
    void cancel() override;
    bool keepsBackgroundWork() const override;
    bool waitingForBackground() const override;
    void yieldTurn() override;
    bool steer(const QString &id, const QJsonArray &content) override;
    QString accountId() const override { return m_account.id; }
    bool stopTask(const QString &taskId) override;
    // Where a process this stream no longer needs goes while its background tasks run.
    void setKeeper(std::function<void(CliProcess *)> keep) { m_keep = std::move(keep); }
    CliProcess *process() const { return m_cli; }
    // The prompt as the stream-json user message the CLI reads (uuid = its echo's).
    // `priority` "next": for a turn that runs already, read at its next step.
    static QByteArray userLine(const QByteArray &prompt, const QString &uuid,
                               const QString &priority = {});
    void answerPermission(const QString &requestId, bool allow, const QString &message) override;
    // Ask mode: prompts go to the user through this bridge (owned by the stream).
    using HostToolRunner =
        std::function<void(const QString &, const QJsonObject &, const QString &, HostToolReply)>;
    void setBridge(PermissionBridge *bridge, HostToolRunner runHostTool = {});

private:
    void onStdout();
    void onFinished(int code);
    static void trace(const QByteArray &line);
    void finishOnce(bool ok);
    void fail(const QString &type, const QString &message);
    Outcome outcome(bool ok, const QJsonArray &content, bool cancelled) const;
    // Hands the process (and its running background tasks) to the keeper.
    void keepProcess();

    AccountRef m_account;
    QStringList m_args;
    QByteArray m_prompt;
    QString m_cwd;
    std::function<void(const LimitReport &)> m_limitSink;
    std::function<void(const Outcome &)> m_outcomeSink;
    CliProcess *m_cli;
    bool m_adopted = false; // m_cli was already running
    // This turn's message, as the CLI echoes it.
    const QString m_uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    std::function<void(CliProcess *)> m_keep;
    QByteArray m_buffer;
    QByteArray m_stderr;
    LineDecoder m_decoder;
    QPointer<PermissionBridge> m_bridge; // lives with the process, may go before the stream
    bool m_sawOutput = false;
    bool m_done = false;
    // The turn's messages reported to the outcome sink so far (-1: nothing yet).
    qsizetype m_announced = -1;
    qint64 m_lines = 0; // stdout lines read (a held result waits for silence)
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
    bool takesNote() const override { return true; }
    ProviderStream *stream(const ChatRequest &request, QObject *parent) override;
    bool probeContext(const QString &sessionKey, const QString &model, const QString &workingDir,
                      QObject *context, std::function<void(const QVariantMap &)> done) override;
    void testConnection(std::function<void(bool, QString)> done) override;

    void setAccountSource(AccountSource s) { m_account = std::move(s); }
    // Claude models that are out (the public catalog): the ones newer than the installed CLI
    // knows join its list, by full id, until the CLI itself lists them.
    using ReleaseSource = std::function<QList<ReleasedModel>()>;
    void setReleaseSource(ReleaseSource s) { m_releases = std::move(s); }
    void setSessionMap(SessionMap get, SessionStoreFn set)
    {
        m_getSession = std::move(get);
        m_setSession = std::move(set);
    }
    // Told the session whose CLI process ended: its background tasks ended with it.
    void setProcessEndedSink(std::function<void(const QString &)> sink)
    {
        m_processes->ended = std::move(sink);
    }
    // Told how a background task ended in a process its session no longer uses (another
    // account took over): session, task id, failed, summary.
    void setTaskEndedSink(
        std::function<void(const QString &, const QString &, bool, const QString &)> sink)
    {
        m_processes->taskEnded = std::move(sink);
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
    // What a CLI conversation that saw `history` still has to be told of `messages`:
    // nullopt = it is not where Skyrix's history stands. `partial`: its last turn was stopped
    // or failed midway, so it holds that turn's message and what the agent did of it.
    static std::optional<QByteArray> continuation(const QJsonArray &messages,
                                                  const QString &history, bool partial,
                                                  const QString &note = {});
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
    // A process kept for `key` (its background tasks run on): the session's next turn
    // takes it. One not taken in a while gets its input closed (it finishes the tasks and
    // exits); one the next turn cannot continue is ended.
    void keep(const QString &key, CliProcess *cli);
    CliProcess *takeKept(const QString &key);
    // Reports a session's process that is gone (setProcessEndedSink), unless a newer one
    // works for it already.
    void watchProcess(const QString &sessionKey, CliProcess *cli);
    struct Processes {
        QHash<QString, QPointer<CliProcess>> latest; // session → its newest process
        std::function<void(const QString &)> ended;
        std::function<void(const QString &, const QString &, bool, const QString &)> taskEnded;
    };
    // The process's tasks run to their end without the session (see CliProcess::finishTasks).
    void finishAlone(const QString &sessionKey, CliProcess *cli);
    std::shared_ptr<Processes> m_processes = std::make_shared<Processes>();

    AccountSource m_account;
    ReleaseSource m_releases;
    QHash<QString, QPointer<CliProcess>> m_kept;
    SessionMap m_getSession;
    SessionStoreFn m_setSession;
    std::function<void(const LimitReport &)> m_limitSink;
    bool m_turnsDisabled = false;
    bool m_bridgeEnabled = true;
    std::function<QString(const QString &)> m_pluginDir;
    std::function<QStringList(const QString &, const QString &)> m_foreignSkills;
    mutable QString m_modelsKey; // plan + JSON + released ids that m_models was read from
    mutable QList<ModelInfo> m_models;
};

} // namespace skyrix::claudecli
