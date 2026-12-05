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
                 {"prompt", QJsonObject{{"type", "string"},
                                        {"description", "The full task for the agent."}}}}},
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

bool SessionManager::isAgentTool(const QString &name) { return name == QLatin1String(kAgentTool); }

void SessionManager::installAgentTool() { m_tools->add(std::make_unique<AgentTool>()); }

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
    const auto proj = parent ? project(parent->projectId) : std::nullopt;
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
                                                        : parent->permission;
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
    run.job = job;
    run.started.start();
    m_agentRuns.insert(s.id, run);
    const QString childId = s.id;
    QPointer<SessionManager> self(this);
    job->setCancel([self, childId] {
        if (self && self->m_runs.contains(childId))
            self->interrupt(childId);
    });
    // After the caller has the job: a turn that fails at once ends it right away.
    QTimer::singleShot(0, this, [this, childId, prompt] {
        if (!m_agentRuns.contains(childId))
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
    if (!req.appendSystem.isEmpty() || req.tools.isEmpty())
        req.appendSystem += role; // an official CLI source takes it this way
    // No nesting, no questions to the user, no plans to approve, no to-do tray.
    const QStringList allowed = it != m_agentRuns.constEnd() ? it->tools : QStringList();
    QList<ToolSpec> tools;
    for (const ToolSpec &t : req.tools) {
        if (isAgentTool(t.name) || isPlanTool(t.name) || isRelayTool(t.name) ||
            t.name == QLatin1String("ask_user") || t.name == QLatin1String("todo"))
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
    int started = 0;
    for (const Run::Call &call : it->calls) {
        if (!isAgentTool(call.name) || started >= kMaxParallelAgents)
            continue;
        const ITool *tool = toolFor(sessionId, call.name);
        if (!tool || m_permissions.decide(sessionId, *tool, call.input, it->ctx, it->mode) !=
                         PermissionService::Decision::Allow)
            continue;
        m_agentJobs.insert(call.id, {sessionId, startAgent(sessionId, call.id, call.input)});
        ++started;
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

void SessionManager::agentProgress(const QString &childId, const QString &line)
{
    const auto a = m_agentRuns.constFind(childId);
    if (a == m_agentRuns.constEnd() || !m_runs.contains(a->parentId))
        return;
    for (const Run::Call &c : m_runs.value(a->parentId).calls)
        if (c.id == a->callId && c.row >= 0) {
            TranscriptModel *t = transcriptFor(a->parentId);
            const QString text = t->at(c.row).text;
            t->setText(c.row, (text.isEmpty() ? QString() : text + QLatin1Char('\n')) + line);
            m_runs[a->parentId].status = a->def + QStringLiteral(": ") + line;
            if (a->parentId == m_currentSession)
                emit runningChanged(); // the status line names the step
        }
}

void SessionManager::agentTurnEnded(const QString &childId)
{
    const auto a = m_agentRuns.find(childId);
    if (a == m_agentRuns.end())
        return;
    const AgentRun run = *a;
    m_agentRuns.erase(a);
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
    const bool lastIsAnswer = !history.isEmpty() &&
                              history.last().role == QLatin1String("assistant") &&
                              history.last().stopReason != QLatin1String("tool_use");
    const qint64 secs = run.started.isValid() ? run.started.elapsed() / 1000 : 0;
    const QString took =
        secs >= 60 ? tr("%1 min %2 s").arg(secs / 60).arg(secs % 60) : tr("%1 s").arg(secs);
    const QString meta = (calls == 1 ? tr("1 tool call") : tr("%1 tool calls").arg(calls)) +
                         QStringLiteral(" · ") + took;
    if (!run.job)
        return;
    if (lastIsAnswer && !report.isEmpty())
        run.job->complete({report, false, meta});
    else
        run.job->complete(
            {report.isEmpty()
                 ? tr("The subagent stopped before it reported (stopped, failed or out of "
                      "steps). Nothing came back.")
                 : tr("The subagent stopped before it finished. Its last words:\n\n") + report,
             true, tr("stopped")});
}

void SessionManager::stopAgentsOf(const QString &parentId)
{
    QStringList children;
    for (auto it = m_agentRuns.cbegin(); it != m_agentRuns.cend(); ++it)
        if (it->parentId == parentId)
            children << it.key();
    for (const QString &c : children)
        interrupt(c);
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
