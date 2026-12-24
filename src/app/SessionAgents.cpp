// SessionManager: subagents. The main agent hands a self-contained task to another agent
// with the `agent` tool: a session under the main one (kind "agent", hidden from the
// sidebar) runs the task with the agent's own prompt, tools and model, and its final
// report is the tool's result. Several calls in one response run at once. Approvals a
// subagent needs show in the main session's window.

#include "app/SessionManager.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QTimer>
#include <QUuid>

#include "core/AgentDefs.h"
#include "core/Skills.h"
#include "core/ToolLabels.h"
#include "providers/IProvider.h"
#include "providers/ProviderRegistry.h"
#include "tools/ToolRegistry.h"

namespace skyrix {

namespace {

const char *kAgentTool = "agent";

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

// The `agent` tool as the model sees it. The run itself is started by the session
// manager (it needs the call's id to start calls of one response at once).
class AgentTool : public ITool {
public:
    QString name() const override { return QLatin1String(kAgentTool); }
    QString description() const override
    {
        return QStringLiteral(
            "Hands a self-contained task to a subagent, which works on it alone with its own "
            "context and tools and returns only its final report. Use it for broad searches "
            "or research that would fill your context, or for independent tasks that can run "
            "at the same time (call it several times in one response). The subagent does not "
            "see this conversation: put everything it needs into `prompt`, and say what its "
            "report should contain. Agents are listed in the system prompt.");
    }
    QJsonObject inputSchema() const override
    {
        return {
            {"type", "object"},
            {"properties",
             QJsonObject{
                 {"agent", QJsonObject{{"type", "string"},
                                       {"description", "Name of the agent; general-purpose when "
                                                       "omitted."}}},
                 {"description",
                  QJsonObject{{"type", "string"},
                              {"description", "A short label for the task (3-6 words)."}}},
                 {"prompt",
                  QJsonObject{{"type", "string"}, {"description", "The full task for the agent."}}},
                 {"background",
                  QJsonObject{{"type", "boolean"},
                              {"description",
                               "Run it in the background: you get its id at once and keep "
                               "working. Its report reaches you as soon as it ends: with the "
                               "results of your next tool calls, or as a message if you have "
                               "ended your turn. agent_control wait waits for it."}}}}},
            {"required", QJsonArray{"description", "prompt"}}};
    }
    // Starting one asks nothing: the subagent's own calls are approved one by one.
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override
    {
        const QString agent = input.value("agent").toString().trimmed();
        const QString what = input.value("description").toString().simplified().left(80);
        return agent.isEmpty() || agent == QLatin1String("general-purpose")
                   ? what
                   : agent + QStringLiteral(" · ") + what;
    }
    QString icon() const override { return QStringLiteral("bot"); }
    ToolJob *start(const QJsonObject &, const ToolContext &, QObject *parent) override
    {
        return new ImmediateJob({QStringLiteral("The agent tool runs through the session."), true,
                                 QStringLiteral("error")},
                                parent);
    }
};

// The main agent's handle on its subagents: list them, look at one, pause, resume,
// stop, rename or send it a message.
class AgentControlTool : public ITool {
public:
    using Run = std::function<ToolResult(const ToolContext &, const QJsonObject &)>;
    using Wait = std::function<ToolJob *(const ToolContext &, const QJsonObject &, QObject *)>;
    AgentControlTool(Run run, Wait wait) : m_run(std::move(run)), m_wait(std::move(wait)) {}
    QString name() const override { return QStringLiteral("agent_control"); }
    QString description() const override
    {
        return QStringLiteral(
            "Manages the subagents you started (ids like a1): list (all, with state), status "
            "(one: state, last step, report), pause (after its current step), resume, stop "
            "(ends it; its report so far comes back), rename (title), message (text: a "
            "follow-up; a finished agent continues with it and reports again), wait (until "
            "the one with id, or any of yours in the background, ends: its report is the "
            "result; use it when you cannot go on without the report).");
    }
    QJsonObject inputSchema() const override
    {
        return {{"type", "object"},
                {"properties",
                 QJsonObject{{"action", QJsonObject{{"type", "string"},
                                                    {"enum", QJsonArray{"list", "status", "pause",
                                                                        "resume", "stop", "rename",
                                                                        "message", "wait"}}}},
                             {"id", QJsonObject{{"type", "string"}}},
                             {"title", QJsonObject{{"type", "string"}}},
                             {"text", QJsonObject{{"type", "string"}}}}},
                {"required", QJsonArray{"action"}}};
    }
    ToolKind kind() const override { return ToolKind::Read; } // its own subagents only
    QString title(const QJsonObject &input) const override
    {
        const QString id = input.value("id").toString();
        return input.value("action").toString() +
               (id.isEmpty() ? QString() : QStringLiteral(" ") + id);
    }
    QString icon() const override { return QStringLiteral("bot"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override
    {
        if (input.value("action").toString() == QLatin1String("wait"))
            return m_wait(ctx, input, parent);
        return new ImmediateJob(m_run(ctx, input), parent);
    }

private:
    Run m_run;
    Wait m_wait;
};

} // namespace

// A subagent's run as a tool job: done when the subagent's turn ends. It may finish
// before the main agent's loop reaches its call (calls of one response start together).
class SessionManager::AgentJob : public ToolJob {
public:
    explicit AgentJob(QObject *parent) : ToolJob(parent) {}
    void setCancel(std::function<void()> cancel) { m_cancel = std::move(cancel); }
    void complete(const ToolResult &r)
    {
        if (m_done)
            return;
        m_done = true;
        m_result = r;
        if (m_attached)
            emit finished(r);
    }
    void attach()
    {
        if (m_attached)
            return;
        m_attached = true;
        if (m_done)
            QTimer::singleShot(0, this, [this] { emit finished(m_result); });
    }
    void cancel() override
    {
        if (!m_done && m_cancel)
            m_cancel();
    }

private:
    std::function<void()> m_cancel;
    ToolResult m_result;
    bool m_done = false;
    bool m_attached = false;
};

// agent_control wait: done when a subagent hands over its report (or none is left to).
class SessionManager::ReportWaitJob : public ToolJob {
public:
    ReportWaitJob(QString childId, QObject *parent) : ToolJob(parent), childId(std::move(childId))
    {
    }
    const QString childId; // empty: any subagent of the session
    std::function<void()> onCancel;
    void complete(const ToolResult &r)
    {
        if (std::exchange(m_done, true))
            return;
        QTimer::singleShot(0, this, [this, r] { emit finished(r); });
    }
    void cancel() override
    {
        if (!std::exchange(m_done, true) && onCancel)
            onCancel();
    }

private:
    bool m_done = false;
};

bool SessionManager::isAgentTool(const QString &name) { return name == QLatin1String(kAgentTool); }

void SessionManager::installAgentTool()
{
    m_tools->add(std::make_unique<AgentTool>());
    connect(this, &SessionManager::currentChanged, this, &SessionManager::agentsChanged);
    // A watched subagent belongs to its session: another session ends watching it.
    connect(this, &SessionManager::currentChanged, this, [this] { watchAgent({}); });
    connect(this, &SessionManager::agentsChanged, this, [this] {
        if (!m_watchedAgent.isEmpty())
            emit watchedAgentChanged();
    });
    connect(this, &SessionManager::currentChanged, this, &SessionManager::hooksChanged);
    m_tools->add(std::make_unique<AgentControlTool>(
        [this](const ToolContext &ctx, const QJsonObject &input) {
            return agentControl(ctx.sessionId, input);
        },
        [this](const ToolContext &ctx, const QJsonObject &input, QObject *parent) {
            return waitForAgents(ctx.sessionId, input, parent);
        }));
}

QString SessionManager::agentsDir() const
{
    // Next to the user's skills (~/.skyrix-code/agents; dev runs use their own folder).
    const QString skills = m_skills ? m_skills->userDir() : SkillCatalog::defaultUserDir();
    return QFileInfo(skills).dir().filePath(QStringLiteral("agents"));
}

QString SessionManager::agentsPrompt(const QString &root) const
{
    return QStringLiteral("\n\n") + agentsPromptSection(agentDefinitions(root, agentsDir()));
}

QVariantList SessionManager::agentList() const
{
    QVariantList out;
    for (const AgentDef &d : agentDefinitions(currentProjectPath(), agentsDir()))
        out.append(QVariantMap{{"name", d.name},
                               {"description", d.description},
                               {"scope", d.scope},
                               {"model", d.model},
                               {"tools", d.tools},
                               {"path", d.path}});
    return out;
}

// The model a definition asks for: "" / inherit = the main agent's; a family alias
// ("sonnet") = that family's newest model of the same source, else of any source; an id
// as given. Unknown: the main agent's.
std::pair<QString, QString> SessionManager::agentModel(const QString &wanted,
                                                       const SessionRecord &parent) const
{
    const QString inherited = parent.model.isEmpty() ? m_model : parent.model;
    const std::pair<QString, QString> fallback{inherited, parent.provider};
    const QString w = wanted.trimmed().toLower();
    if (w.isEmpty() || !m_registry)
        return fallback;
    auto search = [&](IProvider *p) -> std::pair<QString, QString> {
        if (!p || !p->isConfigured())
            return {};
        for (const ModelInfo &mi : p->models())
            if (mi.id.toLower() == w)
                return {mi.id, p->id()};
        static const QStringList families{"fable", "opus", "sonnet", "haiku"};
        if (!families.contains(w))
            return {};
        // Newest of the family: the highest version in the name ("Sonnet 5.5" > "Sonnet 5").
        QString best, bestName;
        for (const ModelInfo &mi : p->models()) {
            const QString n = (mi.displayName.isEmpty() ? mi.id : mi.displayName).toLower();
            if (!n.contains(w) && !mi.id.toLower().contains(w))
                continue;
            if (best.isEmpty() || QString::compare(n, bestName, Qt::CaseInsensitive) > 0) {
                best = mi.id;
                bestName = n;
            }
        }
        return best.isEmpty() ? std::pair<QString, QString>{}
                              : std::pair<QString, QString>{best, p->id()};
    };
    if (auto r = search(m_registry->provider(parent.provider)); !r.first.isEmpty())
        return r;
    for (IProvider *p : m_registry->all())
        if (auto r = search(p); !r.first.isEmpty())
            return r;
    return fallback;
}

SessionManager::AgentJob *SessionManager::startAgent(const QString &parentId, const QString &callId,
                                                     const QJsonObject &input)
{
    auto *job = new AgentJob(this);
    const auto parent = m_store.session(parentId);
    auto proj = parent ? project(parent->projectId) : std::nullopt;
    if (proj)
        proj->path = rootOf(parentId);
    const QString name = input.value("agent").toString().trimmed();
    const auto def = findAgent(name.isEmpty() ? QStringLiteral("general-purpose") : name,
                               proj ? proj->path : QString(), agentsDir());
    const QString prompt = input.value("prompt").toString().trimmed();
    auto fail = [job](const QString &text) {
        job->complete({text, true, tr("error")});
        return job;
    };
    if (!parent || !proj)
        return fail(tr("The session no longer exists."));
    if (!def) {
        QStringList names;
        for (const AgentDef &d : agentDefinitions(proj->path, agentsDir()))
            names << d.name;
        return fail(tr("There is no agent named \"%1\". Available: %2.")
                        .arg(name, names.join(QStringLiteral(", "))));
    }
    if (prompt.isEmpty())
        return fail(tr("The prompt is empty: give the agent its task."));

    const auto [model, provider] = agentModel(def->model, *parent);
    const QDateTime now = QDateTime::currentDateTime();
    SessionRecord s;
    s.id = newId();
    s.projectId = parent->projectId;
    s.parentId = parent->id;
    s.kind = QStringLiteral("agent");
    s.title = input.value("description").toString().simplified().left(80);
    if (s.title.isEmpty())
        s.title = def->name;
    s.model = model;
    s.provider = provider;
    s.effort = parent->effort.isEmpty() ? m_effort : parent->effort;
    // The main agent's mode as it runs now (Plan: the subagent only reads too).
    const QString mode = m_runs.contains(parentId) && !m_runs.value(parentId).mode.isEmpty()
                             ? m_runs.value(parentId).mode
                         : parent->permission.isEmpty() ? m_permission
                                                        : effectiveMode(parent->permission);
    s.permission = mode;
    s.createdAt = now;
    s.updatedAt = now;
    if (!m_store.addSession(s))
        return fail(tr("The subagent could not be started (storage)."));

    AgentRun run;
    run.parentId = parentId;
    run.callId = callId;
    run.def = def->name;
    run.prompt = def->prompt;
    run.tools = nativeToolNames(def->tools);
    run.started.start();
    run.handle = QStringLiteral("a%1").arg(++m_agentCount[parentId]);
    run.title = s.title;
    run.state = QStringLiteral("running");
    const bool background = input.value("background").toBool();
    run.background = background;
    if (!background)
        run.job = job;
    m_agentRuns.insert(s.id, run);
    const QString childId = s.id;
    // The call's row, once the loop has reached it (calls of one response start first).
    if (const auto r = m_runs.constFind(parentId); r != m_runs.constEnd())
        for (const Run::Call &c : r->calls)
            if (c.id == callId && c.row >= 0)
                linkAgentRow(childId, c.row);
    emit agentsChanged();
    if (background) // the main agent goes on; the report comes as a message
        job->complete({tr("Started subagent %1 (%2) in the background. Its report arrives as a "
                          "message when it ends; manage it with agent_control.")
                           .arg(run.handle, def->name),
                       false, run.handle});
    QPointer<SessionManager> self(this);
    job->setCancel([self, childId] {
        if (self && self->m_runs.contains(childId))
            self->interrupt(childId);
    });
    // After the caller has the job: a turn that fails at once ends it right away.
    QTimer::singleShot(0, this, [this, childId, prompt] {
        // Stopped before its first turn (the main agent was stopped): it never starts.
        const auto a = m_agentRuns.constFind(childId);
        if (a == m_agentRuns.constEnd() || a->state != QLatin1String("running") ||
            !a->stoppedBy.isEmpty())
            return;
        if (!deliver(childId, prompt))
            agentTurnEnded(childId);
    });
    return job;
}

void SessionManager::adaptAgentRequest(const QString &sessionId, ChatRequest &req) const
{
    const auto it = m_agentRuns.constFind(sessionId);
    const QString role =
        QStringLiteral("\n\n# Your role\nYou are a subagent (\"%1\"): the main agent "
                       "gave you one task. Work on it alone: the user does not see your "
                       "messages and nobody answers questions. When you are done, end "
                       "with your final report: what you found or changed, concisely, "
                       "with file paths. That report is all the main agent receives.")
            .arg(it != m_agentRuns.constEnd() ? it->def : QString()) +
        (it != m_agentRuns.constEnd() && !it->prompt.isEmpty() ? QStringLiteral("\n\n") + it->prompt
                                                               : QString());
    req.system += role;
    // Plan mode reaches a subagent as reading only: it has no plan to hand in.
    if (const auto s = m_store.session(sessionId); s && s->permission == QLatin1String("plan"))
        req.system += QStringLiteral(
            "\n\nIgnore the Plan mode note above about submit_plan: you cannot change anything "
            "and do not hand in a plan; put what you found and what you would change into "
            "your report.");
    if (!req.appendSystem.isEmpty() || req.tools.isEmpty())
        req.appendSystem += role; // an official CLI source takes it this way
    // No nesting, no questions to the user, no plans to approve, no to-do tray.
    const QStringList allowed = it != m_agentRuns.constEnd() ? it->tools : QStringList();
    QList<ToolSpec> tools;
    for (const ToolSpec &t : req.tools) {
        if (isAgentTool(t.name) || t.name == QLatin1String("agent_control") || isPlanTool(t.name) ||
            isTitleTool(t.name) || isRelayTool(t.name) || t.name == QLatin1String("ask_user") ||
            t.name == QLatin1String("todo"))
            continue;
        if (!allowed.isEmpty() && !allowed.contains(t.name))
            continue;
        tools.append(t);
    }
    req.tools = tools;
}

void SessionManager::prestartAgents(const QString &sessionId)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return;
    for (const Run::Call &call : it->calls) {
        if (!isAgentTool(call.name))
            continue;
        const ITool *tool = toolFor(sessionId, call.name);
        if (!tool || m_permissions.decide(sessionId, *tool, call.input, it->ctx, it->mode) !=
                         PermissionService::Decision::Allow)
            continue;
        m_agentJobs.insert(call.id, {sessionId, startAgent(sessionId, call.id, call.input)});
    }
}

ToolJob *SessionManager::agentJob(const QString &sessionId, const QString &callId,
                                  const QJsonObject &input)
{
    AgentJob *job = m_agentJobs.take(callId).second;
    if (!job)
        job = startAgent(sessionId, callId, input);
    job->attach();
    return job;
}

void SessionManager::detachAgents(const QString &sessionId)
{
    QStringList children;
    for (auto a = m_agentRuns.cbegin(); a != m_agentRuns.cend(); ++a)
        if (a->parentId == sessionId && !a->background &&
            (a->state == QLatin1String("running") || a->state == QLatin1String("paused")))
            children << a.key();
    for (const QString &child : std::as_const(children)) {
        AgentRun &a = m_agentRuns[child];
        a.background = true;
        const QPointer<AgentJob> job = std::exchange(a.job, {});
        if (job)
            job->complete({tr("Subagent %1 (%2) works on in the background: the user wrote to you "
                              "meanwhile. Its report arrives as a message when it ends; do not "
                              "start it again.")
                               .arg(a.handle, a.def),
                           false, a.handle});
    }
    // agent_control wait: the same.
    const QList<QPointer<ReportWaitJob>> waiters = m_reportWaiters.take(sessionId);
    for (const QPointer<ReportWaitJob> &w : waiters)
        if (w)
            w->complete({tr("Still working; the user wrote to you meanwhile. The report arrives "
                            "as a message when it ends."),
                         false, tr("running")});
    if (!children.isEmpty() && sessionId == m_currentSession)
        emit agentsChanged();
}

void SessionManager::linkHostAgent(const QString &sessionId, const QString &childId,
                                   const QString &toolId)
{
    const auto it = m_runs.constFind(sessionId);
    if (it == m_runs.cend())
        return;
    if (!toolId.isEmpty()) { // the CLI says which call it is
        m_agentRuns[childId].toolId = toolId;
        linkAgentRow(childId, it->cliToolRows.value(toolId, -1));
        return;
    }
    // Else the newest agent call that leads nowhere yet.
    const TranscriptModel *t = transcriptFor(sessionId);
    int row = -1;
    for (int r : it->cliToolRows)
        if (r > row && r < t->rowCount() && t->at(r).link.isEmpty() &&
            t->at(r).tool == QLatin1String("mcp__skyrix__agent"))
            row = r;
    linkAgentRow(childId, row);
}

void SessionManager::agentProgress(const QString &childId, const QString &line)
{
    const auto a = m_agentRuns.find(childId);
    if (a == m_agentRuns.end())
        return;
    a->lastStep = line;
    ++a->steps;
    if (a->parentId == m_currentSession)
        emit agentsChanged();
    if (!a->job || !m_runs.contains(a->parentId) || a->row < 0)
        return; // in the background: only its status shows the step
    TranscriptModel *t = transcriptFor(a->parentId);
    const QString text = t->at(a->row).text;
    t->setText(a->row, (text.isEmpty() ? QString() : text + QLatin1Char('\n')) + line);
    m_runs[a->parentId].status = a->def + QStringLiteral(": ") + line;
    if (a->parentId == m_currentSession)
        emit runningChanged(); // the status line names the step
}

void SessionManager::agentTurnEnded(const QString &childId)
{
    const auto a = m_agentRuns.find(childId);
    if (a == m_agentRuns.end() ||
        (a->state != QLatin1String("running") && a->state != QLatin1String("paused")))
        return;
    if (!m_queues.value(childId).isEmpty())
        return; // a follow-up message continues it; that turn reports
    // The report: the text of the subagent's last answer.
    const QList<MessageRecord> history = m_store.messages(childId);
    QString report;
    int calls = 0;
    for (const MessageRecord &m : history) {
        if (m.role != QLatin1String("assistant"))
            continue;
        QStringList parts;
        for (const auto &v : m.content) {
            const QJsonObject b = v.toObject();
            if (b.value("type").toString() == QLatin1String("text"))
                parts << b.value("text").toString();
            else if (b.value("type").toString() == QLatin1String("tool_use"))
                ++calls;
        }
        if (!parts.isEmpty())
            report = parts.join(QStringLiteral("\n\n")).trimmed();
    }
    const bool finished = a->stoppedBy.isEmpty() && !history.isEmpty() &&
                          history.last().role == QLatin1String("assistant") &&
                          history.last().stopReason != QLatin1String("tool_use") &&
                          !isPartialTurn(history.last()) && !report.isEmpty();
    const qint64 secs = a->started.isValid() ? a->started.elapsed() / 1000 : 0;
    const QString took =
        secs >= 60 ? tr("%1 min %2 s").arg(secs / 60).arg(secs % 60) : tr("%1 s").arg(secs);
    a->meta = tr("%n tool calls", "", int(calls)) + QStringLiteral(" · ") + took;
    a->state = finished                  ? QStringLiteral("done")
               : !a->stoppedBy.isEmpty() ? QStringLiteral("stopped")
                                         : QStringLiteral("failed");
    a->report = report;
    a->pauseAsked = false;
    const AgentRun run = *a;
    if (run.parentId == m_currentSession)
        emit agentsChanged();

    QString text;
    if (finished)
        text = report;
    else if (!run.stoppedBy.isEmpty())
        text = (run.stoppedBy == QLatin1String("user") ? tr("The user stopped the subagent.")
                                                       : tr("Stopped as you asked.")) +
               (report.isEmpty() ? QString() : tr(" Its last words:\n\n") + report);
    else
        text = report.isEmpty()
                   ? tr("The subagent stopped before it reported (failed or out of steps). "
                        "Nothing came back.")
                   : tr("The subagent stopped before it finished. Its last words:\n\n") + report;
    if (!run.background) { // the main agent waits for it (if still): the tool's result
        if (run.job)
            run.job->complete({text, !finished, finished ? run.meta : run.state});
        m_agentRuns[childId].job.clear();
        return;
    }
    // Stopped on purpose (by the user, the main agent, or with the main agent): nothing
    // to hand over, and no new turn for the main agent. Only who waits for it hears.
    if (!run.stoppedBy.isEmpty()) {
        m_agentReports[run.parentId].append({childId, QString()});
        handOverReports(run.parentId);
        return;
    }
    // In the background: the report goes to the main agent at once, on its own channel
    // (the user's queue is the user's). For the model, in English.
    const QString heading =
        QStringLiteral("Subagent %1 (%2, \"%3\") %4:")
            .arg(run.handle, run.def, run.title, finished ? QStringLiteral("finished") : run.state);
    m_agentReports[run.parentId].append({childId, heading + QStringLiteral("\n\n") + text});
    handOverReports(run.parentId);
}

QStringList SessionManager::takeAgentReports(const QString &parentId, const QString &childId)
{
    const auto it = m_agentReports.find(parentId);
    if (it == m_agentReports.end())
        return {};
    QStringList out;
    for (qsizetype i = 0; i < it->size();) {
        if (childId.isEmpty() || it->at(i).childId == childId) {
            const AgentReport r = it->takeAt(i);
            if (!r.text.isEmpty())
                out << r.text;
        } else {
            ++i;
        }
    }
    if (it->isEmpty())
        m_agentReports.erase(it);
    return out;
}

void SessionManager::handOverReports(const QString &parentId)
{
    // Who waits for a subagent gets its report (or hears it ended without one).
    QList<QPointer<ReportWaitJob>> &waiters = m_reportWaiters[parentId];
    for (qsizetype i = 0; i < waiters.size();) {
        ReportWaitJob *w = waiters.at(i);
        if (!w) {
            waiters.removeAt(i);
            continue;
        }
        bool ended = false; // the awaited one is over, with or without a report
        for (const AgentReport &r : m_agentReports.value(parentId))
            if (w->childId.isEmpty() || r.childId == w->childId)
                ended = true;
        if (!ended) {
            ++i;
            continue;
        }
        waiters.removeAt(i);
        const QStringList reports = takeAgentReports(parentId, w->childId);
        if (!reports.isEmpty()) {
            w->complete({reports.join(QStringLiteral("\n\n---\n\n")), false,
                         tr("%n reports", "", int(reports.size()))});
        } else {
            const QString line = w->childId.isEmpty() ? QString() : agentLine(w->childId);
            w->complete(
                {tr("Stopped before it reported. %1").arg(line).trimmed(), false, tr("stopped")});
        }
    }
    if (waiters.isEmpty())
        m_reportWaiters.remove(parentId);
    // Stops nobody waited for: nothing to tell.
    if (const auto it = m_agentReports.find(parentId); it != m_agentReports.end()) {
        it->removeIf([](const AgentReport &r) { return r.text.isEmpty(); });
        if (it->isEmpty())
            m_agentReports.erase(it);
    }
    if (!m_agentReports.contains(parentId))
        return;
    // The main agent is idle: a turn of its own right away. While it works, its next tool
    // results take them (or the end of its turn).
    if (!m_runs.contains(parentId))
        QTimer::singleShot(0, this, [this, parentId] { deliverAgentReports(parentId); });
}

ToolJob *SessionManager::waitForAgents(const QString &parentId, const QJsonObject &input,
                                       QObject *parent)
{
    const QString id = input.value("id").toString().trimmed();
    QString child;
    if (!id.isEmpty()) {
        child = agentByHandle(parentId, id);
        if (child.isEmpty())
            return new ImmediateJob(
                {tr("No subagent \"%1\" in this session. Use action list.").arg(id), true,
                 tr("error")},
                parent);
    }
    if (const QStringList ready = takeAgentReports(parentId, child); !ready.isEmpty())
        return new ImmediateJob({ready.join(QStringLiteral("\n\n---\n\n")), false,
                                 tr("%n reports", "", int(ready.size()))},
                                parent);
    bool running = false;
    for (auto it = m_agentRuns.cbegin(); it != m_agentRuns.cend(); ++it)
        if (it->parentId == parentId && (child.isEmpty() || it.key() == child) &&
            (it->state == QLatin1String("running") || it->state == QLatin1String("paused")))
            running = true;
    if (!running) {
        if (child.isEmpty())
            return new ImmediateJob({tr("None of your subagents is running."), false, {}}, parent);
        const AgentRun r = m_agentRuns.value(child);
        return new ImmediateJob(
            {agentLine(child) +
                 (r.report.isEmpty() ? QString() : QStringLiteral("\n\n") + r.report),
             false, r.state},
            parent);
    }
    auto *job = new ReportWaitJob(child, parent);
    QPointer<ReportWaitJob> guard(job);
    job->onCancel = [this, parentId, guard] {
        if (auto it = m_reportWaiters.find(parentId); it != m_reportWaiters.end())
            it->removeAll(guard);
    };
    m_reportWaiters[parentId].append(job);
    return job;
}

QJsonArray SessionManager::reportBlocks(const QString &sessionId, const QStringList &reports)
{
    QJsonArray blocks;
    TranscriptModel *t = transcriptFor(sessionId);
    for (const QString &r : reports) {
        blocks.append(QJsonObject{{"type", "text"}, {"text", r}, {"skyrix_relay", "agent"}});
        TranscriptModel::Item item{QStringLiteral("relay"), r};
        item.icon = QStringLiteral("agent");
        t->append(item);
    }
    return blocks;
}

void SessionManager::deliverAgentReports(const QString &parentId)
{
    if (m_runs.contains(parentId) || !m_store.session(parentId))
        return; // busy: its next tool results or the end of its turn take them
    const QStringList reports = takeAgentReports(parentId);
    if (reports.isEmpty())
        return;
    MessageRecord m;
    m.sessionId = parentId;
    m.role = QStringLiteral("user");
    m.content = reportBlocks(parentId, reports);
    if (!m_store.appendMessage(m))
        return;
    touch(parentId);
    m_runs[parentId].turnSeq = m.seq; // startTurn keeps it
    startTurn(parentId);
}

QString SessionManager::agentByHandle(const QString &parentId, const QString &handle) const
{
    const QString h = handle.trimmed().toLower();
    for (auto it = m_agentRuns.cbegin(); it != m_agentRuns.cend(); ++it)
        if (it->parentId == parentId && (it->handle == h || it.key() == handle))
            return it.key();
    return {};
}

QString SessionManager::agentLine(const QString &childId) const
{
    const AgentRun r = m_agentRuns.value(childId);
    QString line = QStringLiteral("%1  %2 (%3)  %4").arg(r.handle, r.title, r.def, r.state);
    if (const auto run = m_runs.constFind(childId);
        run != m_runs.constEnd() && run->awaitingApproval)
        line += tr(", waiting for the user's approval");
    if (!r.lastStep.isEmpty() &&
        (r.state == QLatin1String("running") || r.state == QLatin1String("paused")))
        line += tr(", last step: %1").arg(r.lastStep);
    if (!r.meta.isEmpty())
        line += QStringLiteral(", ") + r.meta;
    return line;
}

bool SessionManager::holdAgent(const QString &sessionId)
{
    const auto a = m_agentRuns.find(sessionId);
    if (a == m_agentRuns.end() || !a->pauseAsked)
        return false;
    a->pauseAsked = false;
    a->state = QStringLiteral("paused");
    if (auto r = m_runs.find(sessionId); r != m_runs.end())
        r->status = tr("Paused");
    if (a->parentId == m_currentSession)
        emit agentsChanged();
    return true;
}

bool SessionManager::agentDo(const QString &childId, const QString &action, const QString &arg,
                             const QString &by, QString *error)
{
    const auto a = m_agentRuns.find(childId);
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    if (a == m_agentRuns.end())
        return fail(tr("There is no such subagent."));
    const bool live = a->state == QLatin1String("running") || a->state == QLatin1String("paused");
    const QString parentId = a->parentId;
    if (action == QLatin1String("stop")) {
        if (!live)
            return fail(tr("It already ended (%1).").arg(a->state));
        a->stoppedBy = by;
        if (m_runs.contains(childId))
            interrupt(childId);
        else
            agentTurnEnded(childId);
    } else if (action == QLatin1String("pause")) {
        if (a->state != QLatin1String("running"))
            return fail(tr("Only a running subagent can pause (it is %1).").arg(a->state));
        a->pauseAsked = true; // after its current step
    } else if (action == QLatin1String("resume")) {
        if (a->state != QLatin1String("paused") && !a->pauseAsked)
            return fail(tr("It is not paused (it is %1).").arg(a->state));
        const bool held = a->state == QLatin1String("paused");
        a->pauseAsked = false;
        a->state = QStringLiteral("running");
        if (held)
            startTurn(childId);
    } else if (action == QLatin1String("rename")) {
        const QString title = arg.simplified().left(80);
        if (title.isEmpty())
            return fail(tr("The title is empty."));
        a->title = title;
        if (auto s = m_store.session(childId)) {
            s->title = title;
            m_store.updateSession(*s);
        }
    } else if (action == QLatin1String("message")) {
        const QString text = arg.trimmed();
        if (text.isEmpty())
            return fail(tr("The message is empty."));
        if (live) { // after its current turn; a paused one goes on with it
            m_queues[childId].append({newId(), text, {}});
            if (a->state == QLatin1String("paused")) {
                a->state = QStringLiteral("running");
                if (auto r = m_runs.find(childId); r != m_runs.end()) {
                    // The held step: its results stay, the turn goes on, then the message.
                    startTurn(childId);
                }
            }
        } else { // ended: it continues with the message and reports again, as a message
            a->state = QStringLiteral("running");
            a->stoppedBy.clear();
            a->report.clear();
            a->meta.clear();
            a->job.clear();
            a->started.restart();
            if (!deliver(childId, text))
                return fail(tr("The message could not be delivered."));
        }
    } else {
        return fail(tr("Unknown action \"%1\".").arg(action));
    }
    if (parentId == m_currentSession)
        emit agentsChanged();
    return true;
}

ToolResult SessionManager::agentControl(const QString &parentId, const QJsonObject &input)
{
    const QString action = input.value("action").toString();
    if (action == QLatin1String("list")) {
        QStringList lines;
        for (auto it = m_agentRuns.cbegin(); it != m_agentRuns.cend(); ++it)
            if (it->parentId == parentId)
                lines << agentLine(it.key());
        lines.sort();
        return {lines.isEmpty() ? tr("No subagents in this session yet.")
                                : lines.join(QLatin1Char('\n')),
                false, tr("%n agents", "", int(lines.size()))};
    }
    const QString child = agentByHandle(parentId, input.value("id").toString());
    if (child.isEmpty())
        return {tr("No subagent \"%1\" in this session. Use action list.")
                    .arg(input.value("id").toString()),
                true, tr("error")};
    if (action == QLatin1String("status")) {
        const AgentRun r = m_agentRuns.value(child);
        QString text = agentLine(child);
        if (!r.report.isEmpty())
            text += QStringLiteral("\n\n") + r.report;
        return {text, false, r.state};
    }
    QString error;
    const QString arg = action == QLatin1String("rename") ? input.value("title").toString()
                                                          : input.value("text").toString();
    if (!agentDo(child, action, arg, QStringLiteral("main agent"), &error))
        return {error, true, tr("error")};
    return {tr("Done: %1").arg(agentLine(child)), false, action};
}

QVariantMap SessionManager::agentMap(const QString &childId) const
{
    const auto a = m_agentRuns.constFind(childId);
    if (a == m_agentRuns.constEnd())
        return {};
    const auto run = m_runs.constFind(childId);
    return {{"id", childId},
            {"handle", a->handle},
            {"name", a->def},
            {"title", a->title},
            {"state", a->pauseAsked ? QStringLiteral("pausing") : a->state},
            {"lastStep", a->lastStep},
            {"report", a->report},
            {"meta", a->meta},
            {"steps", a->steps},
            {"waiting", run != m_runs.constEnd() && run->awaitingApproval}};
}

QVariantList SessionManager::agents() const
{
    QList<std::pair<qint64, QVariantMap>> rows;
    for (auto it = m_agentRuns.cbegin(); it != m_agentRuns.cend(); ++it)
        if (it->parentId == m_currentSession)
            rows.append({it->handle.mid(1).toLongLong(), agentMap(it.key())});
    std::sort(rows.begin(), rows.end(),
              [](const auto &x, const auto &y) { return x.first > y.first; });
    QVariantList out;
    for (const auto &r : rows)
        out.append(r.second);
    return out;
}

bool SessionManager::agentAction(const QString &id, const QString &action, const QString &arg)
{
    if (action == QLatin1String("open")) // its own conversation, watched in the main view
        return watchAgent(id);
    return agentDo(id, action, arg, QStringLiteral("user"), nullptr);
}

QVariantMap SessionManager::watchedAgent() const
{
    if (m_watchedAgent.isEmpty())
        return {};
    QVariantMap m = agentMap(m_watchedAgent);
    if (m.isEmpty()) { // from the history (an earlier run of the app)
        const auto s = m_store.session(m_watchedAgent);
        if (!s)
            return {};
        m = {{"id", s->id}, {"title", s->title}, {"state", QString()}};
    }
    const auto run = m_runs.constFind(m_watchedAgent);
    m.insert("running", run != m_runs.constEnd());
    m.insert("status", run != m_runs.constEnd() ? run->status : QString());
    return m;
}

QAbstractItemModel *SessionManager::watchedTranscript()
{
    return m_watchedAgent.isEmpty() ? &m_sideEmpty : transcriptFor(m_watchedAgent);
}

bool SessionManager::watchAgent(const QString &id)
{
    if (!id.isEmpty()) {
        const auto s = m_store.session(id);
        if (!s || !s->isAgent() || s->parentId != m_currentSession)
            return false;
    }
    if (m_watchedAgent == id)
        return true;
    m_watchedAgent = id;
    emit watchedTranscriptChanged();
    emit watchedAgentChanged();
    return true;
}

void SessionManager::linkAgentRows(const QString &sessionId, TranscriptModel *t)
{
    QList<SessionRecord> children = m_store.agentSessions(sessionId);
    if (children.isEmpty())
        return;
    for (int row = 0; row < t->rowCount(); ++row) {
        const TranscriptModel::Item &item = t->at(row);
        if (item.kind != QLatin1String("tool") ||
            (item.tool != QLatin1String(kAgentTool) &&
             item.tool != QLatin1String("mcp__skyrix__agent")))
            continue;
        // The first unused subagent session with this task (its title is the description).
        for (qsizetype i = 0; i < children.size(); ++i) {
            const QString task = children[i].title;
            if (item.title == task || item.title.endsWith(QStringLiteral(" · ") + task)) {
                t->setLink(row, children.takeAt(i).id);
                break;
            }
        }
    }
}

void SessionManager::linkAgentRow(const QString &childId, int row)
{
    const auto a = m_agentRuns.find(childId);
    if (a == m_agentRuns.end() || row < 0)
        return;
    a->row = row;
    transcriptFor(a->parentId)->setLink(row, childId);
}

void SessionManager::stopAgentsOf(const QString &parentId)
{
    QStringList children;
    for (auto it = m_agentRuns.cbegin(); it != m_agentRuns.cend(); ++it)
        if (it->parentId == parentId)
            children << it.key();
    for (const QString &c : children) {
        AgentRun &a = m_agentRuns[c];
        if (a.state != QLatin1String("running") && a.state != QLatin1String("paused"))
            continue;
        a.stoppedBy = QStringLiteral("user");
        m_queues.remove(c);
        if (m_runs.contains(c))
            interrupt(c); // ends it through runEnded
        else
            agentTurnEnded(c); // not started yet
    }
    // Started for calls the loop never reached: nobody waits for them.
    for (auto it = m_agentJobs.begin(); it != m_agentJobs.end();) {
        if (it->first == parentId) {
            if (it->second)
                it->second->deleteLater();
            it = m_agentJobs.erase(it);
        } else {
            ++it;
        }
    }
}

void SessionManager::runEnded(const QString &sessionId)
{
    if (m_agentRuns.contains(sessionId))
        QTimer::singleShot(0, this, [this, sessionId] {
            if (!m_runs.contains(sessionId))
                agentTurnEnded(sessionId);
        });
}

QString SessionManager::approvalSession() const
{
    const auto own = m_runs.constFind(m_currentSession);
    if (own != m_runs.constEnd() && own->awaitingApproval)
        return m_currentSession;
    // A subagent of this session waiting for the user.
    for (auto it = m_agentRuns.cbegin(); it != m_agentRuns.cend(); ++it)
        if (it->parentId == m_currentSession)
            if (const auto r = m_runs.constFind(it.key());
                r != m_runs.constEnd() && r->awaitingApproval)
                return it.key();
    return m_currentSession;
}

bool SessionManager::shownHere(const QString &sessionId) const
{
    if (sessionId == m_currentSession)
        return true;
    const auto a = m_agentRuns.constFind(sessionId);
    return a != m_agentRuns.constEnd() && a->parentId == m_currentSession;
}

} // namespace skyrix
