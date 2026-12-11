// SessionManager: MCP servers of the projects (tools for the native agent loop).
#include "app/SessionManager.h"

#include <QDir>

#include "mcp/McpHost.h"
#include "tools/LspTool.h"
#include "tools/McpTools.h"
#include "tools/ToolRegistry.h"

namespace skyrix {

void SessionManager::setMcpHost(McpHost *host)
{
    m_mcp = host;
    if (!host)
        return;
    // The agent's own MCP tools (list, add, remove, resources).
    if (!m_tools->find(QStringLiteral("mcp_servers"))) {
        m_tools->add(std::make_unique<McpServersTool>(host));
        m_tools->add(std::make_unique<McpAddServerTool>(host));
        m_tools->add(std::make_unique<McpRemoveServerTool>(host));
        m_tools->add(std::make_unique<McpResourcesTool>(host));
        m_tools->add(std::make_unique<McpReadResourceTool>(host));
    }
    // Servers start when their project is opened, so their tools are there for the
    // first message (starting a server can take seconds, e.g. `npx`).
    auto ensureCurrent = [this] {
        if (const QString root = currentProjectPath(); !root.isEmpty())
            m_mcp->ensure(root);
    };
    connect(this, &SessionManager::currentChanged, host, ensureCurrent);
    ensureCurrent();
}

void SessionManager::setLspHost(LspHost *host)
{
    m_lsp = host;
    if (host && !m_tools->find(QStringLiteral("lsp")))
        m_tools->add(std::make_unique<LspTool>(host));
    if (host && !m_tools->find(QStringLiteral("lsp_rename")))
        m_tools->add(std::make_unique<LspRenameTool>(host));
}

QString SessionManager::currentProjectPath() const
{
    // The open session's folder (its sandbox), else the project's (a draft).
    if (!m_currentSession.isEmpty())
        if (const QString root = rootOf(m_currentSession); !root.isEmpty())
            return root;
    const auto p = project(m_currentProject);
    return p ? QDir::cleanPath(p->path) : QString();
}

ITool *SessionManager::toolFor(const QString &sessionId, const QString &name) const
{
    if (ITool *t = m_tools->find(name))
        return t;
    if (!m_mcp || !name.startsWith(QLatin1String("mcp__")))
        return nullptr;
    const QString root = rootOf(sessionId);
    return root.isEmpty() ? nullptr : m_mcp->find(root, name);
}

QList<ToolSpec> SessionManager::toolSpecs(const QString &root, const QString &mode) const
{
    const bool plan = mode == QLatin1String("plan");
    QList<ToolSpec> out = m_tools->specs(plan);
    // The side chat's messages: only where a pair exists (startTurn adds them).
    out.erase(std::remove_if(out.begin(), out.end(),
                             [plan](const ToolSpec &t) {
                                 return isRelayTool(t.name) || isTitleTool(t.name) ||
                                        (isPlanTool(t.name) && !plan);
                             }),
              out.end());
    // MCP tools may do anything (they ask every time): not in plan mode.
    if (m_mcp && !plan)
        out += m_mcp->specs(QDir::cleanPath(root));
    return out;
}

QString SessionManager::mcpPrompt(const QString &rootIn)
{
    if (!m_mcp)
        return {};
    const QString root = QDir::cleanPath(rootIn);
    m_mcp->ensure(root); // picks up edits of .mcp.json
    const QString instructions = m_mcp->instructions(root);
    if (instructions.isEmpty())
        return {};
    return QStringLiteral("\n\n# MCP servers\nTools named mcp__<server>__<tool> come from these "
                          "servers. Their notes:\n\n") +
           instructions;
}

} // namespace skyrix
