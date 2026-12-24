// SessionManager: Skyrix's own tools for an official CLI model source (the Claude plan).
// The CLI calls them over Skyrix's MCP bridge as mcp__skyrix__<name>: the side chat's
// messages, the to-do list, the browser, the language servers (lsp) and Skyrix's subagents (agent /
// agent_control). Skyrix decides about
// them with the user's permission mode and rules, as for its own agent; what would ask waits
// in the same approval card as the CLI's own prompts. The CLI's own subagent tool is off:
// subagents are Skyrix's, shown and controlled in the Info panel.

#include "app/SessionManager.h"

#include <QDir>
#include <QUuid>

#include <algorithm>

namespace skyrix {

namespace {
constexpr auto kHostApproval = "skyrix-host-"; // ids of approvals Skyrix answers itself
} // namespace

bool SessionManager::isHostApproval(const QString &id)
{
    return id.startsWith(QLatin1String(kHostApproval));
}

void SessionManager::offerHostTools(const QString &sessionId, ChatRequest &req, bool side,
                                    const QString &mode, const QString &root)
{
    const auto session = m_store.session(sessionId);
    const bool agent = session && session->isAgent();
    // Claude Code's own subagents never run: subagents are Skyrix's (older and newer name).
    req.disallowedTools << QStringLiteral("Task") << QStringLiteral("Agent");

    QStringList names;
    // The side chat's messages, where a pair exists.
    if (side)
        names << QStringLiteral("send_to_main");
    else if (!sideIdOf(sessionId).isEmpty())
        names << QStringLiteral("send_to_side_chat");
    // The first turn: the agent names the session before it answers.
    const bool title = !side && !agent && needsTitle(sessionId);
    if (title)
        names << QStringLiteral("session_title");
    if (!side) {
        // The to-do list the user follows beside the chat (shown above the composer).
        names << QStringLiteral("todo");
        // The browser (only while it is there) and, for the main agent, Skyrix's subagents.
        // Plan mode offers what only reads (ToolRegistry::specs).
        for (const ToolSpec &t : m_tools->specs(mode == QLatin1String("plan")))
            if (t.name.startsWith(QLatin1String("browser_")) || t.name == QLatin1String("lsp") ||
                (!agent && (isAgentTool(t.name) || t.name == QLatin1String("agent_control"))))
                names << t.name;
    }
    QList<ToolSpec> specs;
    for (const QString &n : names)
        if (const ITool *t = m_tools->find(n)) {
            specs << t->spec();
            // Calls of one response run side by side: subagents all start at once.
            specs.last().concurrent =
                isAgentTool(n) || n == QLatin1String("agent_control") || n == QLatin1String("lsp");
        }
    if (specs.isEmpty())
        return;
    req.hostTools = specs;
    QPointer<SessionManager> self(this);
    req.runHostTool = [self, sessionId](const QString &name, const QJsonObject &input,
                                        const QString &toolId, HostToolReply reply) {
        if (!self) {
            reply(QStringLiteral("Skyrix is closing."), true);
            return;
        }
        self->runHostTool(sessionId, name, input, toolId, std::move(reply));
    };

    QStringList notes;
    if (const QString ask =
            title ? titlePrompt(sessionId, QStringLiteral("mcp__skyrix__session_title"))
                  : QString();
        !ask.isEmpty())
        notes << ask;
    if (names.contains(QStringLiteral("send_to_side_chat")))
        notes << QStringLiteral(
            "The user has a side chat open next to this session (another agent that reads the "
            "project). Messages from it arrive as user messages starting with \"Message from the "
            "side chat:\"; answer it with the send_to_side_chat tool when it asks you something.");
    if (names.contains(QStringLiteral("lsp")))
        notes << QStringLiteral(
            "The project's language servers run in Skyrix: the mcp__skyrix__lsp tool gives a "
            "file's diagnostics, where a symbol is defined, its references, its type and docs "
            "(hover) and a file's outline. Prefer it to searching text when you need what the "
            "code means.");
    if (names.contains(QStringLiteral("agent"))) {
        const QString defs = agentsPrompt(QDir::cleanPath(root));
        notes << QStringLiteral(
                     "Subagents run in Skyrix, the app the user works in: delegate with the "
                     "mcp__skyrix__agent tool and manage running ones with "
                     "mcp__skyrix__agent_control. The built-in Task tool is not available.") +
                     defs;
    }
    if (std::any_of(names.cbegin(), names.cend(),
                    [](const QString &n) { return n.startsWith(QLatin1String("browser_")); }))
        notes << QStringLiteral(
            "The user's browser panel in Skyrix is available through the mcp__skyrix__browser_* "
            "tools (open a page, read it, click, type). Work from browser_snapshot: act on "
            "elements by their ref (browser_click, browser_type, browser_select); each action "
            "answers with what it changed on the page, so take a new snapshot only after a big "
            "change and a screenshot only to check how something looks. Do not drive the page "
            "with browser_eval scripts when a click or typing can do it.");
    if (!notes.isEmpty())
        req.appendSystem += (req.appendSystem.isEmpty() ? QString() : QStringLiteral("\n\n")) +
                            notes.join(QStringLiteral("\n\n"));
}

void SessionManager::runHostTool(const QString &sessionId, const QString &name,
                                 const QJsonObject &input, const QString &toolId,
                                 HostToolReply reply)
{
    auto it = m_runs.find(sessionId);
    ITool *tool = toolFor(sessionId, name);
    if (it == m_runs.end() || !tool) {
        reply(tr("Not available now."), true);
        return;
    }
    if (isRelayTool(name)) {
        const ToolResult r = relay(sessionId, input.value("message").toString().trimmed());
        reply(r.content, r.isError);
        return;
    }
    switch (m_permissions.decide(sessionId, *tool, input, it->ctx, it->mode)) {
    case PermissionService::Decision::Allow:
        startHostTool(sessionId, name, input, toolId, std::move(reply));
        return;
    case PermissionService::Decision::Deny:
        reply(tr("Not allowed: the user's permission rules or Plan mode block this. Do not try "
                 "another way to do the same; tell the user what you needed instead."),
              true);
        return;
    case PermissionService::Decision::Ask:
        break;
    }
    // In the approval card with Claude Code's own prompts; approve()/deny() answer it.
    const QString id = QLatin1String(kHostApproval) + QString::number(++it->hostSeq);
    it->hostReplies.insert(id, std::move(reply));
    it->cliApprovals.append({id, name, input, toolId});
    it->awaitingApproval = true;
    it->status = tr("Waiting for your approval");
    if (shownHere(sessionId)) {
        emit permissionChanged();
        emit runningChanged();
    }
}

void SessionManager::startHostTool(const QString &sessionId, const QString &name,
                                   const QJsonObject &input, const QString &toolId,
                                   HostToolReply reply)
{
    const auto it = m_runs.constFind(sessionId);
    ITool *tool = toolFor(sessionId, name);
    if (it == m_runs.constEnd() || !tool) {
        reply(tr("The turn has ended."), true);
        return;
    }
    // A subagent of the CLI turn: Skyrix's own (Info panel, agent_control).
    const QString callId = QStringLiteral("host-") + QUuid::createUuid().toString(QUuid::Id128);
    ToolJob *job =
        isAgentTool(name) ? agentJob(sessionId, callId, input) : tool->start(input, it->ctx, this);
    if (isAgentTool(name)) // its row is the CLI's call
        for (auto a = m_agentRuns.cbegin(); a != m_agentRuns.cend(); ++a)
            if (a->parentId == sessionId && a->callId == callId) {
                linkHostAgent(sessionId, a.key(), toolId);
                break;
            }
    connect(job, &ToolJob::finished, this, [this, sessionId, job, reply](const ToolResult &r) {
        job->deleteLater();
        QString text = r.content.isEmpty() ? tr("(no output)") : r.content;
        // Reports of background subagents that ended meanwhile come with the result: the
        // CLI's turn takes no message until it ends.
        if (m_runs.contains(sessionId))
            if (const QStringList reports = takeAgentReports(sessionId); !reports.isEmpty()) {
                reportBlocks(sessionId, reports); // their rows
                text += QStringLiteral("\n\n") + reports.join(QStringLiteral("\n\n---\n\n"));
            }
        reply(text, r.isError, r.images);
    });
}

} // namespace skyrix
