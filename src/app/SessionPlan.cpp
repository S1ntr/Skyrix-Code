// SessionManager: Plan mode with an approved plan. In Plan mode the agent only reads,
// then hands its plan over (native: the submit_plan tool; Claude Code: its own
// ExitPlanMode, through the permission bridge). The run waits; the user approves it and
// picks the mode to build it in, or asks for changes, and the same turn goes on.

#include "app/SessionManager.h"

#include <QJsonArray>
#include <QJsonObject>

#include "tools/ToolRegistry.h"

namespace skyrix {

namespace {

const char *kSubmitPlan = "submit_plan";

class SubmitPlanTool : public ITool {
public:
    QString name() const override { return QLatin1String(kSubmitPlan); }
    QString description() const override
    {
        return QStringLiteral(
            "Plan mode: hands your finished plan to the user for approval. Write it in Markdown: "
            "the goal, the steps in order (files and what changes in them), how you will verify "
            "it, and open risks. The user approves it (then you carry it out with the tools) or "
            "asks for changes. Call it once the plan is complete; do not paste the plan as a "
            "reply instead.");
    }
    QJsonObject inputSchema() const override
    {
        return {{"type", "object"},
                {"properties",
                 QJsonObject{{"title", QJsonObject{{"type", "string"},
                                                   {"description", "A short name for the plan"}}},
                             {"plan", QJsonObject{{"type", "string"},
                                                  {"description", "The plan in Markdown"}}}}},
                {"required", QJsonArray{"plan"}}};
    }
    ToolKind kind() const override { return ToolKind::Read; } // allowed in Plan mode
    QString title(const QJsonObject &input) const override
    {
        const QString t = input.value("title").toString().simplified();
        return t.isEmpty() ? QStringLiteral("Plan") : t.left(80);
    }
    QString icon() const override { return QStringLiteral("plan"); }
    // Never started: SessionManager waits for the user (nextTool).
    ToolJob *start(const QJsonObject &, const ToolContext &, QObject *parent) override
    {
        return new ImmediateJob({QStringLiteral("Waiting for the user."), false, {}}, parent);
    }
};

} // namespace

bool SessionManager::isPlanTool(const QString &name) { return name == QLatin1String(kSubmitPlan); }

void SessionManager::installPlanTool() { m_tools->add(std::make_unique<SubmitPlanTool>()); }

QVariantMap SessionManager::planRequest() const
{
    const auto it = m_runs.constFind(m_currentSession);
    if (m_currentSession.isEmpty() || it == m_runs.constEnd())
        return {};
    // Claude Code's own plan, waiting at its permission prompt.
    if (!it->cliApprovals.isEmpty() &&
        it->cliApprovals.first().tool == QLatin1String("ExitPlanMode")) {
        const QJsonObject in = it->cliApprovals.first().input;
        return {{"title", tr("Plan")}, {"plan", in.value("plan").toString()}, {"cli", true}};
    }
    if (!it->awaitingPlan || it->callIndex < 0 || it->callIndex >= it->calls.size())
        return {};
    const QJsonObject in = it->calls[it->callIndex].input;
    const QString title = in.value("title").toString().simplified();
    return {{"title", title.isEmpty() ? tr("Plan") : title},
            {"plan", in.value("plan").toString()},
            {"cli", false}};
}

void SessionManager::approvePlan(const QString &buildMode)
{
    auto it = m_runs.find(m_currentSession);
    if (it == m_runs.end())
        return;
    const QString mode = buildMode == QLatin1String("auto") || buildMode == QLatin1String("full")
                             ? effectiveMode(buildMode)
                             : QStringLiteral("ask");
    const bool cli = !it->cliApprovals.isEmpty() &&
                     it->cliApprovals.first().tool == QLatin1String("ExitPlanMode");
    if (!cli && !it->awaitingPlan)
        return;
    // The session builds in the chosen mode from now on (this turn included).
    it->mode = mode;
    setPermission(mode);
    if (cli) {
        answerCli(m_currentSession, true, {});
    } else {
        it->awaitingPlan = false;
        finishTool(m_currentSession,
                   {tr("The user approved the plan. Permission mode is now %1. Carry the plan out "
                       "step by step with the tools, then report what you did and how you "
                       "verified it.")
                        .arg(mode == QLatin1String("full")   ? QStringLiteral("Full auto")
                             : mode == QLatin1String("auto") ? QStringLiteral("Auto-edit")
                                                             : QStringLiteral("Ask")),
                    false, tr("approved")});
    }
    emit planChanged();
}

void SessionManager::revisePlan(const QString &feedback)
{
    auto it = m_runs.find(m_currentSession);
    if (it == m_runs.end())
        return;
    const QString what = feedback.trimmed();
    const QString content =
        what.isEmpty() ? tr("The user did not approve the plan yet. Ask what to change.")
                       : tr("The user wants the plan changed: %1\nRevise it (still in Plan mode, "
                            "reading only) and submit it again.")
                             .arg(what);
    if (!it->cliApprovals.isEmpty() &&
        it->cliApprovals.first().tool == QLatin1String("ExitPlanMode")) {
        answerCli(m_currentSession, false, content);
    } else if (it->awaitingPlan) {
        it->awaitingPlan = false;
        finishTool(m_currentSession, {content, false, tr("changes asked")});
    } else {
        return;
    }
    emit planChanged();
}

} // namespace skyrix
