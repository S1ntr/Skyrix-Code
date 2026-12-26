#pragma once

#include <QAbstractItemModel>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantList>

#include "agent/AgentEvent.h"
#include "app/TranscriptModel.h"
#include "core/AgentTodos.h"
#include "core/BrowserBridge.h"
#include "core/CheckpointStore.h"
#include "core/CommandOutput.h"
#include "core/Hooks.h"
#include "core/PermissionService.h"
#include "core/Sandbox.h"
#include "core/SessionStore.h"
#include "mcp/McpClient.h"
#include "tools/BackgroundProcesses.h"
#include "tools/ToolRegistry.h"

#include <memory>

namespace skyrix {

class ProviderRegistry;
class ProviderStream;
class IProvider;
struct ChatRequest;
class SkillCatalog;
class McpHost;
class LspHost;
class StatsController;

// Projects → sessions, the open session's transcript and the native agent loop.
// Exposed to QML as the `Sessions` singleton; `projects` has the shape the shell
// is built against: {id, name, path, branch, expanded, sessions[{id, title, agent, time,
// running}]}.
class SessionManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList projects READ projects NOTIFY projectsChanged)
    Q_PROPERTY(QString currentProjectId READ currentProjectId NOTIFY currentChanged)
    Q_PROPERTY(QString currentSessionId READ currentSessionId NOTIFY currentChanged)
    Q_PROPERTY(QAbstractItemModel *transcript READ transcript NOTIFY currentChanged)
    // The transcripts as views take them: only the rows that show.
    Q_PROPERTY(QAbstractItemModel *transcriptView READ transcriptView NOTIFY currentChanged)
    // State of the current session's agent turn.
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString status READ status NOTIFY runningChanged)
    Q_PROPERTY(bool waitingForModel READ waitingForModel NOTIFY runningChanged)
    // The history ends with an unanswered user turn and nothing runs.
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY runningChanged)
    // Messages written while the agent works: [{id, text}], oldest first. They are
    // sent one by one as turns finish; a stopped or failed turn pauses the queue.
    Q_PROPERTY(QVariantList queue READ queue NOTIFY queueChanged)
    // Work the agent runs in the background in the current session (its own background
    // commands, and the commands and agents Claude Code leaves running), newest first:
    // [{id, command, detail, running, stopped, failed, exitCode, status, startedAt,
    //   endedAt (ms, 0 while it runs), canStop, hasOutput}].
    Q_PROPERTY(QVariantList backgroundCommands READ backgroundCommands NOTIFY backgroundChanged)
    // The one whose output the user is watching (Info panel), "" = none; its output as a
    // terminal shows it, live while it runs.
    Q_PROPERTY(QString watchedBackground READ watchedBackground WRITE setWatchedBackground NOTIFY
                   watchedBackgroundChanged)
    Q_PROPERTY(QString backgroundOutput READ backgroundOutput NOTIFY backgroundOutputChanged)
    // A tool call waiting for the user's decision in the current session, or empty:
    // {id, tool, title, preview, kind: read|edit|execute, outside: bool}.
    Q_PROPERTY(QVariantMap permissionRequest READ permissionRequest NOTIFY permissionChanged)
    // A question from the agent (ask_user) in the current session, or empty:
    // {id, question, options: [{key, label, description, tag}], allowCustom}.
    Q_PROPERTY(QVariantMap question READ question NOTIFY questionChanged)
    // Plan mode: the plan waiting for approval {title, plan (Markdown), cli} or {}.
    Q_PROPERTY(QVariantMap planRequest READ planRequest NOTIFY planChanged)
    // The agent's to-do list in the current session (`todo` tool, Claude Code's TodoWrite):
    // [{id, text, status: pending | in_progress | completed, activeText}].
    Q_PROPERTY(QVariantList todos READ todos NOTIFY todosChanged)
    // The side panel's browser as the agent's tools see it (browser_*): the panel attaches
    // to it and answers its requests; `active` while the agent uses it.
    Q_PROPERTY(skyrix::BrowserBridge *browser READ browser CONSTANT)
    // Context use of the current session: tokens of the latest model call (prompt +
    // output, -1 when unknown) and the model's context window from the provider API
    // (0 when the provider does not report it).
    Q_PROPERTY(qint64 contextTokens READ contextTokens NOTIFY contextChanged)
    Q_PROPERTY(qint64 contextWindow READ contextWindow NOTIFY contextChanged)
    // For the composer's context meter: {tokens (-1 = nothing sent yet), window (0 = the
    // model does not report it), autoCompactAt (tokens; 0 = no automatic compaction),
    // canCompact, ownContext (an official CLI keeps it), running, model}.
    Q_PROPERTY(QVariantMap contextInfo READ contextInfo NOTIFY contextChanged)
    // The side chat of the current session (/sidechat): {exists, id, model, running, status}.
    // Its own model; it knows the main conversation and only reads.
    Q_PROPERTY(QVariantMap side READ side NOTIFY sideChanged)
    Q_PROPERTY(QAbstractItemModel *sideTranscript READ sideTranscript NOTIFY sideChanged)
    Q_PROPERTY(QAbstractItemModel *sideTranscriptView READ sideTranscriptView NOTIFY sideChanged)
    // Settings → Permissions: [{action: allow|deny, tool, pattern}] (PermissionService).
    Q_PROPERTY(QVariantList permissionRules READ permissionRules WRITE setPermissionRules NOTIFY
                   permissionRulesChanged)
    // Bumped when files are reverted, so change cards re-read turnChanges().
    Q_PROPERTY(int changesRevision READ changesRevision NOTIFY changesRevisionChanged)
    // Run settings of the current session (a new session takes the last used ones).
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY runSettingsChanged)
    Q_PROPERTY(QString effort READ effort WRITE setEffort NOTIFY runSettingsChanged)
    Q_PROPERTY(QString permission READ permission WRITE setPermission NOTIFY runSettingsChanged)
    // A new session works in a sandbox (a git worktree) instead of the project folder.
    Q_PROPERTY(bool sandbox READ sandbox WRITE setSandbox NOTIFY runSettingsChanged)
    // The current project can have sandboxes (it is a git repository).
    Q_PROPERTY(bool sandboxAvailable READ sandboxAvailable NOTIFY currentChanged)
    // The folder the open session works in: its sandbox, else the project (a draft: the project).
    Q_PROPERTY(QString currentRoot READ currentRoot NOTIFY sandboxChanged)
    // The open session's sandbox: {active, preparing, busy, branch, worktree, changes (-1
    // unknown)}.
    Q_PROPERTY(QVariantMap sandboxInfo READ sandboxInfo NOTIFY sandboxChanged)
    // Settings → Advanced. Full auto (no approvals at all) is off until the user allows it;
    // while off, "full" anywhere (old sessions, plan approval) runs as Auto-edit.
    Q_PROPERTY(bool fullAutoAllowed READ fullAutoAllowed WRITE setFullAutoAllowed NOTIFY
                   runSettingsChanged)
    // What the agents call the user (onboarding, Settings → Appearance). "" = no name.
    Q_PROPERTY(QString nickname READ nickname WRITE setNickname NOTIFY nicknameChanged)

public:
    SessionManager(QString dbConnection, ProviderRegistry *registry, StatsController *stats,
                   QObject *parent = nullptr);
    ~SessionManager() override;

    QVariantList projects() const;
    QString currentProjectId() const { return m_currentProject; }
    QString currentSessionId() const { return m_currentSession; }
    QAbstractItemModel *transcript();
    QAbstractItemModel *transcriptView();
    bool running() const;
    int runCount() const { return int(m_runs.size()); } // turns running in all sessions
    // Sessions whose agent is working now (all of them, not just the current one).
    Q_INVOKABLE int activeRunCount() const { return int(m_runs.size()); }
    QString status() const;
    bool waitingForModel() const;
    // Milliseconds since the current session's run last heard from its source (0: not running).
    Q_INVOKABLE qint64 quietMs() const;
    // How far the current session's model call has got, 0..1, while it can be told: a local
    // model reading a long conversation, or compacting. -1 = nothing to show.
    Q_INVOKABLE double progress() const;
    bool canRetry() const;
    QVariantList queue() const;
    QVariantList backgroundCommands() const;
    QString watchedBackground() const { return m_watchedBg; }
    void setWatchedBackground(const QString &id);
    QString backgroundOutput() const { return m_bgText; }
    QVariantMap permissionRequest() const;
    QVariantMap question() const;
    QVariantMap planRequest() const;
    QVariantList todos() const;
    BrowserBridge *browser() const { return m_browser; }
    bool hasSession(const QString &id) const { return m_store.session(id).has_value(); }
    qint64 contextTokens() const;
    qint64 contextWindow() const;
    QVariantMap contextInfo() const;
    int changesRevision() const { return m_changesRevision; }

    QString model() const { return m_model; }
    QString effort() const { return m_effort; }
    QString permission() const { return m_permission; }
    bool sandbox() const { return m_sandbox; }
    void setSandbox(bool on);
    bool sandboxAvailable() const;
    QString currentRoot() const;
    QVariantMap sandboxInfo() const;
    // Tests: the git worktree service.
    void setSandboxService(std::unique_ptr<ISandbox> s) { m_sandboxSvc = std::move(s); }
    void setModel(const QString &model);
    void setEffort(const QString &effort);
    void setPermission(const QString &permission);

    // Accepts a local path or a file:// URL. Returns the project id ("" on failure).
    Q_INVOKABLE QString addProject(const QString &pathOrUrl);
    Q_INVOKABLE void removeProject(const QString &id);
    Q_INVOKABLE void setExpanded(const QString &id, bool expanded);
    // Pinned projects stay at the top of the sidebar, in the order they were pinned.
    Q_INVOKABLE void setPinned(const QString &id, bool pinned);
    Q_INVOKABLE void newSession(const QString &projectId);
    Q_INVOKABLE void openSession(const QString &id);
    Q_INVOKABLE void deleteSession(const QString &id);
    // Sandbox of the open session: count its changes, write them into the project folder,
    // or remove it (the session then works in the project folder).
    Q_INVOKABLE void refreshSandbox();
    Q_INVOKABLE void applySandbox();
    Q_INVOKABLE void discardSandbox();
    // Stops a background command of the current session.
    Q_INVOKABLE void stopBackground(const QString &id);
    // A title of the user's (empty = keep the current one).
    Q_INVOKABLE void renameSession(const QString &id, const QString &title);
    // Projects with the sessions whose title matches `query` (fuzzy) or whose messages
    // contain it, best first; same shape as `projects`, each session with
    // match = title | text. Empty query: `projects`.
    Q_INVOKABLE QVariantList searchSessions(const QString &query) const;
    // Custom slash commands of the current project and the user:
    // [{name, description, argumentHint, scope}] (for the composer's "/" list).
    Q_INVOKABLE QVariantList slashCommandList() const;
    // Starts a turn in the current session (creating it from the draft). False when
    // there is no project or the session is already running.
    // attachments: as Attachments (QML) prepared them ({path, name, kind, mediaType, …}).
    Q_INVOKABLE bool send(const QString &text, const QVariantList &attachments = {});
    // Sends right away: interrupts a running turn first. Empty text sends the
    // oldest queued message instead.
    Q_INVOKABLE bool sendNow(const QString &text, const QVariantList &attachments = {});
    Q_INVOKABLE void sendQueuedNow(const QString &id);
    Q_INVOKABLE void removeQueued(const QString &id);
    // Removes a queued message and returns it for editing in the composer: {text, attachments}.
    Q_INVOKABLE QVariantMap takeQueued(const QString &id);
    Q_INVOKABLE void stop();
    // Re-runs the last turn when the history ends with an unanswered user message.
    Q_INVOKABLE void retry();
    // Answers the pending permission request. scope: "once" | "session".
    Q_INVOKABLE void approve(const QString &scope);
    Q_INVOKABLE void deny();
    // Answers the pending question with option `index`, or with `text` when index < 0.
    Q_INVOKABLE void answerQuestion(int index, const QString &text = {});
    // The plan is approved: the session builds it in `buildMode` (ask | auto | full).
    Q_INVOKABLE void approvePlan(const QString &buildMode);
    Q_INVOKABLE void revisePlan(const QString &feedback);

    // Files the agent changed in a turn of the current session (turn = seq of the
    // user message that started it), compared with their state before the turn:
    // [{path, name, existed, deleted, added, removed, hunks: [{display, added, removed}]}].
    Q_INVOKABLE QVariantList turnChanges(int turnSeq) const;
    Q_INVOKABLE bool revertHunk(int turnSeq, const QString &path, int hunkIndex);
    Q_INVOKABLE bool revertFile(int turnSeq, const QString &path);
    Q_INVOKABLE void revertTurn(int turnSeq);
    // Goes back to before user message `seq`: restores the files changed since,
    // drops the later conversation and returns the message for editing: {text, attachments}
    // (the pictures and files that came with it).
    Q_INVOKABLE QVariantMap rewind(int seq);

    // Summarises the conversation so far and continues from the summary (/compact).
    // `instructions`: what the summary should focus on. Not for official-CLI sources,
    // which keep their own context.
    Q_INVOKABLE bool compact(const QString &instructions = {});
    // Asks the session's source what fills its context (contextInfo.detail); cheap to call
    // often: only when something changed since the last answer and none is pending.
    Q_INVOKABLE void refreshContextDetail();
    QVariantList permissionRules() const;
    void setPermissionRules(const QVariantList &rules);
    // The rules as Claude Code's --allowedTools / --disallowedTools entries (those it can
    // express: commands by prefix, file paths, sites).
    static QStringList cliRules(const QList<PermissionService::Rule> &rules, const QString &action);

    // Side chat (SessionSide.cpp). openSide() creates it for the current session if needed.
    QVariantMap side() const;
    QAbstractItemModel *sideTranscript();
    QAbstractItemModel *sideTranscriptView();
    // Subagents the current project can use: [{name, description, scope, model, tools, path}].
    Q_INVOKABLE QVariantList agentList() const;
    // Hooks of the current project (SessionHooks.cpp): {hooks: [{event, matcher, command,
    // scope, file}], projectCount, userCount, approved, pending, userFile}.
    Q_PROPERTY(QVariantMap hooks READ hooks NOTIFY hooksChanged)
    QVariantMap hooks() const;
    Q_INVOKABLE void approveHooks(); // the project's hooks as they are now
    Q_INVOKABLE void revokeHooks();
    // The current project for the information panel (SessionInfo.cpp): {path, name, memory:
    // [{name, path, bytes, cut}], isRepo, branch, upstream, ahead, behind, files: [{path,
    // status, added, removed, staged}], added, removed}. Git fields arrive asynchronously.
    Q_PROPERTY(QVariantMap projectInfo READ projectInfo NOTIFY projectInfoChanged)
    QVariantMap projectInfo() const { return m_projectInfo; }
    Q_INVOKABLE void refreshProjectInfo();
    // The official CLI's process of a session is gone: nothing it left running runs any more.
    void agentProcessEnded(const QString &sessionId) { endCliTasks(sessionId, false); }
    // Another account of a plan is active now: turns its used-up limit stopped go on there.
    void accountSwitched(const QString &provider, const QString &account);
    // A background command ended in a CLI process the session no longer uses.
    void cliTaskEnded(const QString &sessionId, const QString &taskId, bool failed,
                      const QString &summary);
    // Subagents of the current session, newest first: [{id, handle, name, title, state,
    // lastStep, report, meta, steps, waiting}].
    Q_PROPERTY(QVariantList agents READ agents NOTIFY agentsChanged)
    QVariantList agents() const;
    // pause | resume | stop | rename (arg: title) | message (arg: text) | open (watch it)
    Q_INVOKABLE bool agentAction(const QString &id, const QString &action, const QString &arg = {});
    // A subagent of the current session watched live in the center pane, read only: its
    // entry as in `agents` (plus running, status), or {} when none is watched.
    Q_PROPERTY(QVariantMap watchedAgent READ watchedAgent NOTIFY watchedAgentChanged)
    Q_PROPERTY(QAbstractItemModel *watchedTranscriptView READ watchedTranscriptView NOTIFY
                   watchedTranscriptChanged)
    Q_PROPERTY(QAbstractItemModel *watchedTranscript READ watchedTranscript NOTIFY
                   watchedTranscriptChanged)
    QVariantMap watchedAgent() const;
    QAbstractItemModel *watchedTranscript();
    QAbstractItemModel *watchedTranscriptView();
    // Watches a subagent's session (live or from the history) of the current session;
    // "" goes back to the session.
    Q_INVOKABLE bool watchAgent(const QString &id);
    Q_INVOKABLE bool openSide();
    Q_INVOKABLE bool sendSide(const QString &text);
    Q_INVOKABLE void stopSide();
    Q_INVOKABLE void setSideModel(const QString &modelId);
    Q_INVOKABLE void clearSide(); // starts the side chat over
    // "/sidechat [question]".
    static bool sideCommand(const QString &text);
    // Automatic compaction (not a user setting): a request compacts first when what is
    // sent would leave less than this room in the model's context window for the answer.
    static qint64 compactReserve(qint64 window, qint64 maxOutputTokens);

    // Picks the first available model when none is chosen (providers changed).
    void ensureModel();
    // Dev only (--demo-usage): sample projects/sessions/messages for screenshots.
    void seedDemo();

    static QString relativeTime(const QDateTime &t, const QDateTime &now);
    // Native path with the home folder shortened to "~" (for lists; tooltips keep the full path).
    static QString displayPath(const QString &path);
    static QString readBranch(const QString &projectPath);
    static QString titleFrom(const QString &text);
    // A title the agent gave (session_title): no quotes or full stop around it, at most 60 chars.
    static QString cleanTitle(const QString &raw);
    // History to resend to `targetProvider`. Its own turns go verbatim (thinking
    // signatures stay bound to it); turns of another provider keep only text and
    // tool calls, since signatures and provider block types are not portable.
    // Skyrix-only keys (skyrix_*) are stripped. A tool call without a stored result
    // (crash, stop) gets a synthetic error result so the history stays valid.
    // Consecutive user turns are merged. Stored rows are never rewritten.
    // A compaction boundary is a stored user row holding the summary (skyrix_compact);
    // history then starts from the last one (summary, turns kept verbatim, the rest).
    static QJsonArray buildHistory(const QList<MessageRecord> &messages,
                                   const QString &targetProvider = {});
    static bool isCompactBoundary(const MessageRecord &m);
    static QList<MessageRecord> sinceCompaction(const QList<MessageRecord> &messages);
    static QString compactSummaryOf(const MessageRecord &m);
    // Rough token count of a request (serialized size / 4): no tokenizer for every provider.
    static qint64 estimateTokens(const QJsonArray &messages, const QString &system);
    // User items carry their message seq in `title`; turns in `changeTurns` get a
    // "changes" item (title = turn seq) after their last message.
    static QList<TranscriptModel::Item> itemsFromMessages(const QList<MessageRecord> &messages,
                                                          const ToolRegistry *tools = nullptr,
                                                          const QList<int> &changeTurns = {},
                                                          const QString &projectRoot = {});
    // Row for a tool call a CLI model source ran itself (Claude Code's Read, Bash, …).
    // Paths inside `projectRoot` show relative to it.
    static TranscriptModel::Item cliToolItem(const QString &name, const QJsonObject &input,
                                             const ToolRegistry *tools = nullptr,
                                             const QString &projectRoot = {});
    // The command of a shell call (native `shell`, Claude Code's Bash), empty for others.
    static QString shellCommandOf(const QString &tool, const QJsonObject &input);
    ToolRegistry *tools() const { return m_tools.get(); }
    // Agent Skills: listed in the system prompt, loaded with the `skill` tool.
    void setSkills(SkillCatalog *skills);
    // MCP servers of the projects (SessionMcp.cpp): their tools join the native agent's.
    void setMcpHost(McpHost *host);
    // Language servers: the `lsp` tool, and errors reported after the agent edits a file.
    void setLspHost(LspHost *host);
    QString currentProjectPath() const; // cleaned, empty without a project
    // Agent tool calls per user message before the loop stops and asks to continue.
    static constexpr int kMaxSteps = 100;
    bool fullAutoAllowed() const { return m_fullAutoAllowed; }
    void setFullAutoAllowed(bool on);
    QString nickname() const;
    void setNickname(const QString &name);
    // A plan's limit ran out mid-turn (error "usage_limit"): asked for another account of
    // that provider's service; its name when one took over (the turn then goes on there),
    // empty when none did.
    // `account`: the one whose limit ran out (the turn may still run on an account the user
    // has switched away from); empty where the source does not say.
    void setLimitFailover(
        std::function<QString(const QString &provider, const QString &account)> failover)
    {
        m_limitFailover = std::move(failover);
    }
    static constexpr int kMaxFailovers = 3; // accounts tried per turn
    // The line every agent gets about the user's name ("" without one).
    static QString nicknamePrompt(const QString &name);
    // Asks the agent to keep its to-do list (the native todo tool, or a CLI's own).
    static QString todoPrompt(const QString &tool); // tool: how the prompt names it
    // The mode a run gets: "full" only while the user allows it, Auto-edit otherwise.
    QString effectiveMode(const QString &mode) const;

signals:
    void nicknameChanged();
    void projectsChanged();
    void currentChanged();
    // The draft of `projectId` was sent and became session `sessionId` (just before
    // currentChanged): what was set up in the draft goes with it.
    void draftStarted(const QString &projectId, const QString &sessionId);
    void runningChanged();
    void queueChanged();
    void backgroundChanged();
    void watchedBackgroundChanged();
    void backgroundOutputChanged();
    void runSettingsChanged();
    void sandboxChanged();
    void permissionChanged();
    void questionChanged();
    void planChanged();
    void todosChanged();
    void contextChanged();
    // A model on the user's own machine answered without a known context window: its server
    // says it once the model is loaded (LM Studio), so the model list is worth fetching again.
    void localModelLoaded(const QString &providerId);
    void changesRevisionChanged();
    void sideChanged();
    void permissionRulesChanged();
    void sideRequested(); // /sidechat: the UI shows the side chat
    void agentsChanged();
    void watchedAgentChanged();
    void watchedTranscriptChanged();
    void projectInfoChanged();
    void hooksChanged();

private:
    struct Run {
        QPointer<ProviderStream> stream;
        QHash<int, int> rows; // provider block index → transcript row
        QString model;
        QString servedModel;           // the id the source reports it ran (an alias resolved)
        bool blindNoticeShown = false; // "cannot see pictures" said once per turn
        QString provider;
        QString status;
        // The model owes an answer (a call is out, it thinks or writes): a status that stops
        // changing then means no response, unlike a long tool run.
        bool awaitingModel = true;
        QElapsedTimer heard; // since the source last sent anything
        Usage usage;
        bool callsCounted = false; // the source tells every model call (CallUsage)
        bool sawError = false;
        // Tool phase: calls of the last assistant turn, executed one by one.
        struct Call {
            QString id;
            QString name;
            QJsonObject input;
            int row = -1;
        };
        QList<Call> calls;
        int callIndex = -1;
        QJsonArray results; // tool_result blocks collected so far
        QPointer<ToolJob> job;
        bool awaitingApproval = false;
        bool awaitingAnswer = false;
        bool awaitingPlan = false; // submit_plan: the user reviews the plan
        bool inTools = false;
        int steps = 0;
        int turnSeq = 0; // seq of the user message that started this agent turn
        ToolContext ctx;
        QString mode;
        // Model source runs its own tools (official CLI): rows of the calls it reports.
        bool cliTools = false;
        QHash<QString, int> cliToolRows;
        // Output of the calls still running, as a terminal shows it: id → text so far.
        QHash<QString, std::shared_ptr<CommandOutput>> cliOutput;
        QHash<QString, QJsonObject> cliToolCalls; // its calls: id → {name, input}
        bool interrupted = false; // stopped by the user (Stop, sending now), not failed
        // The plan's limit ran out and another account took over: the turn goes on there.
        QString failoverTo; // that account, until the failed stream has ended
        bool failoverPending = false;
        bool resumeTurn = false; // the next request goes on from the stored partial turn
        int failovers = 0;
        // Claude Code prompts waiting for the user (Ask mode via the MCP bridge), oldest first.
        struct CliApproval {
            QString id;
            QString tool;
            QJsonObject input;
            QString toolId = {}; // a Skyrix tool: the CLI's id of the call
        };
        QList<CliApproval> cliApprovals;
        // Messages the user sent into this turn that the agent has not read yet, oldest first.
        struct Steered {
            QString id;
            MessageRecord message;
            TranscriptModel::Item row;
            QString typed; // as written, for the queue when the turn ends without reading it
            QVariantList attachments;
            QString relayFrom = {};
        };
        QList<Steered> steered;
        // A question an official CLI asks (ask_user shape), answered through the stream.
        QString cliQuestionId;
        QJsonObject cliQuestion;
        // Skyrix tools the CLI called that wait for the user (SessionHostTools): their answers.
        QHash<QString, HostToolReply> hostReplies;
        int hostSeq = 0;
        // Summarising the conversation (/compact or automatic before a request).
        bool compacting = false;
        bool continueAfterCompact = false; // automatic: the request follows
        int keepFrom = 0;                  // first row kept verbatim (0 = all summarised)
        // The model call's progress (see callprogress): a local model reads a long prompt
        // for minutes before anything arrives.
        bool local = false;
        QElapsedTimer called;    // since the request went out
        qint64 promptTokens = 0; // estimated
        bool output = false;     // the model has started answering
        qint64 written = 0;      // characters it wrote
        QElapsedTimer kept;      // since text still being written was last kept (keepRow)
    };

    QHash<QString, double> m_readSpeed; // provider/model → measured prompt tokens per second

    struct Queued {
        QString id;
        QString text;
        QVariantList attachments;
        QString relayFrom; // "side" | "main": a message of the other agent of the pair
    };

    TranscriptModel *transcriptFor(const QString &sessionId);
    // One row of a running turn as its message stores it; {} = not kept.
    static QJsonObject rowBlock(const Run &run, const TranscriptModel::Item &item,
                                const QString &toolId);
    // Puts a row of the running turn on disk, so a crash does not lose the turn.
    void keepRow(const QString &sessionId, const Run &run, int row, const QString &toolId = {});
    bool deliver(const QString &sessionId, const QString &text,
                 const QVariantList &attachments = {}, const QString &relayFrom = {});
    // After the prompt hooks: stores the message (with what the hooks added) and starts the turn.
    bool deliverNow(const QString &sessionId, const QString &text, const QVariantList &attachments,
                    const QString &relayFrom, const QString &hookContext);
    // Whether a message can go into the running turn: the agent reads it at its next step and
    // whatever runs meanwhile runs on.
    bool canSteer(const QString &sessionId) const;
    bool steer(const QString &sessionId, Run::Steered message);
    // The agent has read it: it is part of the conversation from here on.
    void takeSteered(const QString &sessionId, const Run::Steered &message);
    // What a turn that ended never read goes back to the front of the queue.
    void requeueSteered(const QString &sessionId, const Run &run);
    // The turn no longer waits for the subagents it started: they run on and report later.
    void detachAgents(const QString &sessionId);
    void linkHostAgent(const QString &sessionId, const QString &childId, const QString &toolId);
    void retrySession(const QString &sessionId);
    void decideTool(const QString &sessionId, const QString &hookDecision); // permission
    void recordToolResult(const QString &sessionId, const ToolResult &result);
    void notifyHooks(const QString &sessionId, const QString &message); // Notification
    static constexpr int kMaxStopHookRounds = 3;
    static constexpr int kKeepTextMs = 2000;
    void drainQueue(const QString &sessionId);
    void saveQueues(); // app setting "queues": {session id: [text]}
    QString commandsDir() const;
    // keepBackground: work the agent left running in the background (Claude Code's
    // background commands) runs on (sending a message now); otherwise it ends too (Stop).
    void interrupt(const QString &sessionId, bool keepBackground = false);
    // The run only waits for the agent's background work: ends the turn as completed so
    // the queue sends the next message to the same agent (the work runs on).
    bool handOffWaitingTurn(const QString &sessionId);
    void startTurn(const QString &sessionId, bool allowCompact = true);
    bool continueOnOtherAccount(const QString &sessionId);
    // Starts the summary request; on success stores the boundary, then continues the
    // turn when `continueTurn` (automatic compaction).
    // `source`: the rows to summarise (in history order, from sinceCompaction()).
    bool startCompaction(const QString &sessionId, IProvider *provider, const ChatRequest &base,
                         const QList<MessageRecord> &source, int keepFrom,
                         const QString &instructions, bool continueTurn);
    void finishCompaction(const QString &sessionId, bool ok, const QJsonArray &content);
    bool compactSession(const QString &sessionId, const QString &instructions);
    static bool compactCommand(const QString &text); // "/compact" or "/compact <focus>"
    void startTools(const QString &sessionId, const QJsonArray &content);
    void nextTool(const QString &sessionId);
    void runTool(const QString &sessionId);
    void finishTool(const QString &sessionId, const ToolResult &result);
    void finishToolPhase(const QString &sessionId, bool interrupted);
    void recordUsage(const QString &sessionId, const Run &run);
    // A model call the official CLI told about (AgentEvent::CallUsage).
    void recordCall(const QString &sessionId, Run &run, const AgentEvent &e);
    void addChangesCard(const QString &sessionId, int turnSeq);
    int lastUserTurnSeq(const QString &sessionId) const;
    void onEvent(const QString &sessionId, const AgentEvent &e);
    // A model call starts: `promptTokens` to read before anything arrives.
    void startCall(Run &run, IProvider *provider, const ChatRequest &req);
    // Something arrived from the model: the first output measures its reading speed.
    void trackCall(Run &run, const AgentEvent &e);
    double readSpeed(const Run &run) const;
    void onFinished(const QString &sessionId, bool ok, const QJsonArray &content,
                    const QString &stopReason);
    void addError(const QString &sessionId, const QString &title, const QString &text);
    void addNotice(const QString &sessionId, const QString &text);
    // A background task of an official CLI ended (`task`: its description or command).
    void addTaskNotice(const QString &sessionId, const QString &task, bool failed);
    void touch(const QString &sessionId);
    void setCurrent(const QString &projectId, const QString &sessionId);
    void persistRunSettings();
    // Sandbox (SessionSandbox.cpp).
    void startSandboxed(const QString &sessionId, const QString &text,
                        const QVariantList &attachments);
    QString worktreesDir() const;
    // The sidebar's projects and sessions changed: rebuilt once per event loop pass, however
    // many changes a step makes (a send stops a turn, adds a message and starts a turn).
    void rebuildProjects();
    void computeProjects();
    // Sessions waiting for the user (approval, answer, plan), with the parents of waiting
    // subagents.
    QSet<QString> waitingSessions() const;
    QString sideIdOf(const QString &sessionId) const; // "" when it has none
    void noteSide(const QString &sessionId); // sideChanged when it is the current side chat
    QString sidePrompt(const QString &parentId) const;
    static QString conversationText(const QList<MessageRecord> &messages, qsizetype maxChars);
    static bool isRelayTool(const QString &name);
    // Skyrix's tools for an official CLI source over the MCP bridge (SessionHostTools.cpp).
    void offerHostTools(const QString &sessionId, ChatRequest &req, bool side, const QString &mode,
                        const QString &root);
    void runHostTool(const QString &sessionId, const QString &name, const QJsonObject &input,
                     const QString &toolId, HostToolReply reply);
    void startHostTool(const QString &sessionId, const QString &name, const QJsonObject &input,
                       const QString &toolId, HostToolReply reply);
    static bool isHostApproval(const QString &id);
    // MCP prompts of the project's ready servers, as slash commands ("mcp__server__prompt").
    struct McpPromptRef {
        QString command;
        QString server;
        McpPromptDef def;
    };
    QList<McpPromptRef> mcpPrompts(const QString &root) const;
    QString systemPrompt(const ProjectRecord &p, const QString &mode) const;
    std::optional<ProjectRecord> project(const QString &id) const;

    SessionStore m_store;
    ProviderRegistry *m_registry;
    StatsController *m_stats;
    QVariantList m_projects;
    QHash<QString, QString> m_branches; // project id → branch
    QString m_currentProject;
    QString m_currentSession;
    QString m_model;
    QString m_effort = QStringLiteral("high");
    QString m_permission = QStringLiteral("ask");
    bool m_fullAutoAllowed = false;
    bool m_sandbox = false;
    std::unique_ptr<ISandbox> m_sandboxSvc = std::make_unique<Sandbox>();
    QSet<QString> m_sandboxBusy;          // sessions whose sandbox is being made or applied
    QHash<QString, int> m_sandboxChanges; // session -> changed files (last count)
    // Estimated context right after a compaction, until the next request reports usage.
    QHash<QString, qint64> m_compactedAt;
    // The conversation's own size, while the source has reported no context for the session
    // yet (OpenCode reports it when a turn ends, some agents never): estimateContext().
    QHash<QString, qint64> m_estimatedContext;
    QHash<QString, qint64> m_estimatedHistory; // of the stored messages alone
    void estimateContext(const QString &sessionId);
    // A running turn grows it by what it has done so far.
    void estimateRunningContext(const QString &sessionId, const Run &run);
    bool contextEstimated() const;
    QHash<QString, QVariantMap> m_contextDetail; // per session, from probeContext()
    QSet<QString> m_contextProbing;
    // Sources that report their own context (official CLIs, ContextUpdate): used tokens of
    // the latest call per session and the window per model, kept in settings.
    qint64 reportedContext(const QString &sessionId) const;
    qint64 reportedWindow(const QString &model) const;
    TranscriptModel m_draft;
    TranscriptModel m_sideEmpty; // the side chat's transcript before it exists
    QHash<QString, TranscriptModel *> m_transcripts;
    QHash<QString, Run> m_runs;
    QHash<QString, QList<Queued>> m_queues; // session id → queued messages (saved)
    // Sessions whose turn a used-up plan limit ended: they go on once another account of the
    // plan is active (accountSwitched), unless the user did something there meanwhile.
    QSet<QString> m_limitStopped;
    BackgroundProcesses m_background; // the agent's background commands (before m_tools)
    // What Claude Code runs in the background (its own commands and agents), per session.
    struct CliTask {
        QString taskId;
        QString toolId; // the call that started it
        QString command;
        QString description;
        QString outputPath; // the file it writes its output to ("" = none known)
        bool running = true;
        bool failed = false;
        bool stopped = false;
        bool stopAsked = false;
        bool lost = false; // its process is gone without saying how the task ended
        QString summary;
        QDateTime startedAt;
        QDateTime endedAt;
    };
    QHash<QString, QList<CliTask>> m_cliTasks;
    void noteCliTask(const QString &sessionId, const AgentEvent &e);
    // The session's agent process ended with its background work (Stop).
    void endCliTasks(const QString &sessionId, bool stopped = true);
    // The watched background output (Info panel).
    QString m_watchedBg;
    QString m_bgText;
    CommandOutput m_bgOutput{20000};
    qint64 m_bgOffset = 0;
    QTimer m_bgPoll;
    void pollBackgroundOutput();
    std::unique_ptr<ToolRegistry> m_tools = ToolRegistry::createDefault(&m_background);
    PermissionService m_permissions;
    SkillCatalog *m_skills = nullptr;
    std::function<QString(const QString &, const QString &)> m_limitFailover;
    McpHost *m_mcp = nullptr;
    LspHost *m_lsp = nullptr;
    // A tool by name: the built-in ones, then the MCP tools of the session's project.
    ITool *toolFor(const QString &sessionId, const QString &name) const;
    // Specs for a request in `root` (plan mode: read-only tools, no MCP tools).
    QList<ToolSpec> toolSpecs(const QString &root, const QString &mode) const;
    QString mcpPrompt(const QString &root);
    // To-do lists (SessionTodos.cpp): rebuilt from the stored messages on first use.
    mutable QHash<QString, TodoList> m_todos;
    TodoList &todoList(const QString &sessionId) const;
    void installTodoTool();
    void installSideTools(); // send_to_side_chat / send_to_main
    void installPlanTool();  // submit_plan
    // The agent names its session on the first turn (SessionTitle.cpp).
    QSet<QString> m_titled;  // named by the agent in this run of the app
    void installTitleTool(); // session_title
    static bool isTitleTool(const QString &name);
    bool needsTitle(const QString &sessionId) const; // the first turn of a main session
    QString titlePrompt(const QString &sessionId, const QString &toolName) const;
    // Subagents (SessionAgents.cpp): the `agent` tool runs a task in a session under this one.
    class AgentJob;
    struct AgentRun {
        QString parentId;
        QString callId;
        QString toolId;         // an official CLI's id of that call
        QString def;            // the agent's name
        QString prompt;         // the definition's system prompt
        QStringList tools;      // native names allowed; empty = all
        QPointer<AgentJob> job; // the main agent waits for it (none: runs in the background)
        QElapsedTimer started;
        QString handle; // "a1": how the main agent names it
        QString title;  // the task in a few words (renamable)
        QString state;  // running | paused | done | stopped | failed
        bool pauseAsked = false;
        bool background = false; // started with background: its report comes as a message
        QString stoppedBy;       // "user" | "main agent" when stopped on purpose
        QString lastStep;        // the latest tool step, for status
        QString report;          // its final report once it ended
        QString meta;            // "6 tool calls · 14 s"
        int steps = 0;
        int row = -1; // the main agent's row of the call that started it
    };
    // Subagent session id -> its run; kept after it ends (status, follow-up messages).
    QHash<QString, AgentRun> m_agentRuns;
    QHash<QString, int> m_agentCount; // main session id -> subagents started (for handles)
    QVariantMap m_projectInfo;
    // Hooks (SessionHooks.cpp). Runs the matching hooks of `event` and calls `done` with the
    // combined outcome; false (and no call) when none applies.
    QString hooksSettingsFile() const;
    QString rootOf(const QString &sessionId) const;
    QList<HookCommand> activeHooks(const QString &root) const;
    bool runHooks(const QString &sessionId, const QString &event, const QString &tool,
                  QJsonObject payload, std::function<void(const HookOutcome &)> done);
    QString m_hooksKey;                   // what the panel last saw of the hooks
    QHash<QString, int> m_stopHookRounds; // Stop hooks that kept the agent going, per session
    QVariantMap m_demoInfo;               // dev (--demo-usage): the demo projects have no folder
    QPointer<ToolJob> m_gitProbe;
    QString agentByHandle(const QString &parentId, const QString &handle) const;
    bool holdAgent(const QString &sessionId); // paused: true = the next step waits
    ToolResult agentControl(const QString &parentId, const QJsonObject &input);
    bool agentDo(const QString &childId, const QString &action, const QString &arg,
                 const QString &by, QString *error);
    QString agentLine(const QString &childId) const; // one line of status for the model
    // Calls started together with their response, before the loop reaches them:
    // call id -> (main session id, job).
    QHash<QString, std::pair<QString, QPointer<AgentJob>>> m_agentJobs;
    void installAgentTool();
    static bool isAgentTool(const QString &name);
    QString agentsDir() const;
    QString agentsPrompt(const QString &root) const;
    std::pair<QString, QString> agentModel(const QString &wanted,
                                           const SessionRecord &parent) const; // model, provider
    AgentJob *startAgent(const QString &parentId, const QString &callId, const QJsonObject &input);
    void adaptAgentRequest(const QString &sessionId, ChatRequest &req) const;
    void prestartAgents(const QString &sessionId);
    ToolJob *agentJob(const QString &sessionId, const QString &callId, const QJsonObject &input);
    void agentProgress(const QString &childId, const QString &line);
    QVariantMap agentMap(const QString &childId) const; // one entry of agents()
    QString m_watchedAgent;
    // Agent rows of a transcript read from the history: each to its subagent's session
    // (in order, by task).
    void linkAgentRows(const QString &sessionId, TranscriptModel *t);
    // A live agent call's row: linked to the subagent, its steps shown there.
    void linkAgentRow(const QString &childId, int row);
    void agentTurnEnded(const QString &childId);
    // Reports of background subagents on their way to the main agent: never through the
    // user's queue. A waiting `agent_control wait` takes them at once; otherwise they come
    // with the main agent's next tool results, with the result of a Skyrix tool Claude Code
    // calls, or as a message right when its turn ends (before the user's queue).
    class ReportWaitJob;
    struct AgentReport {
        QString childId;
        QString text;
    };
    QHash<QString, QList<AgentReport>> m_agentReports;              // by main session id
    QHash<QString, QList<QPointer<ReportWaitJob>>> m_reportWaiters; // by main session id
    ToolJob *waitForAgents(const QString &parentId, const QJsonObject &input, QObject *parent);
    void handOverReports(const QString &parentId); // to waiters, or a new turn when idle
    QStringList takeAgentReports(const QString &parentId, const QString &childId = {});
    void deliverAgentReports(const QString &parentId); // as a message, when idle
    // Each report as a text block for the model ("skyrix_relay": "agent"), and its row.
    QJsonArray reportBlocks(const QString &sessionId, const QStringList &reports);
    void stopAgentsOf(const QString &parentId);
    void runEnded(const QString &sessionId);        // a run was removed: a subagent's ends its job
    QString approvalSession() const;                // the session whose approval the card shows
    bool shownHere(const QString &sessionId) const; // current session or its subagent
    static bool isPlanTool(const QString &name);
    // An agent's message to the other chat of the pair; the reply for the sending agent.
    ToolResult relay(const QString &fromSession, const QString &message);
    // Agent-to-agent messages since the user last wrote in the pair (by main session id).
    QHash<QString, int> m_relayHops;
    static constexpr int kMaxRelayHops = 6;
    // What a turn that was stopped or failed had shown so far, as an assistant message to
    // store (its text and the CLI's tool calls), so the history keeps it.
    QJsonArray partialTurn(const QString &sessionId, const Run &run);
    // An assistant message kept from a turn that never finished (stop reason
    // "interrupted" or "failed").
    static bool isPartialTurn(const MessageRecord &m);
    void applyCliTodos(const QString &sessionId, const QJsonObject &input);
    void forgetTodos(const QString &sessionId);
    void seedDemoTodos(const QString &sessionId);
    // Browser tools (SessionBrowser.cpp).
    BrowserBridge *m_browser = nullptr;
    void installBrowserTools();
    // "Allow for this session" for Claude Code prompts: tool name, or Bash + command.
    QHash<QString, QSet<QString>> m_cliAllowed;
    static QString cliAllowKey(const QString &tool, const QJsonObject &input);
    static QString cliPath(const Run &run, const QJsonObject &input); // absolute, empty if none
    static bool cliOutside(const Run &run, const QJsonObject &input);
    void cliCheckpoint(const QString &sessionId, Run &run, const QString &tool,
                       const QJsonObject &input);
    void answerCli(const QString &sessionId, bool allow, const QString &message);
    CheckpointStore m_checkpoints;
    int m_changesRevision = 0;
    QTimer m_clock;
    // Sessions waiting for the user (an approval or an answer), for the sidebar; checked
    // while any agent runs (the flags change in many places).
    QTimer m_waitingCheck;
    QSet<QString> m_waiting;
    bool m_projectsDirty = false;
    bool m_projectsPosted = false;
};

} // namespace skyrix
