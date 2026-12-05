#include "core/PermissionService.h"

#include <QJsonDocument>
#include <QUrl>

namespace skyrix {

QString PermissionService::ruleKey(const ITool &tool, const QJsonObject &input)
{
    // Adding an MCP server: "for this session" covers exactly that server, nothing else
    // that happens to use the same command.
    if (tool.name() == QLatin1String("mcp_add_server"))
        return tool.name() + QLatin1Char(':') +
               QString::fromUtf8(QJsonDocument(input).toJson(QJsonDocument::Compact));
    if (tool.kind() == ToolKind::Execute)
        return tool.name() + QLatin1Char(':') + input.value("command").toString().trimmed();
    if (tool.kind() == ToolKind::Network && input.contains("url"))
        return tool.name() + QLatin1Char(':') +
               QUrl(input.value("url").toString()).host().toLower();
    return tool.name();
}

PermissionService::Decision PermissionService::decide(const QString &sessionId, const ITool &tool,
                                                      const QJsonObject &input,
                                                      const ToolContext &ctx,
                                                      const QString &mode) const
{
    if (mode == QLatin1String("full"))
        return Decision::Allow;
    // Network reads change nothing locally: allowed in plan mode, asked (per site)
    // only in ask mode when a specific page is opened. Searching never asks.
    if (tool.kind() == ToolKind::Network) {
        if (mode != QLatin1String("ask") || !input.contains("url") ||
            m_sessionRules.value(sessionId).contains(ruleKey(tool, input)))
            return Decision::Allow;
        return Decision::Ask;
    }
    if (mode == QLatin1String("plan") && tool.kind() != ToolKind::Read)
        return Decision::Deny;

    bool outside = false;
    for (const QString &p : tool.paths(input, ctx))
        outside = outside || !isInsideProject(ctx, p);

    if (m_sessionRules.value(sessionId).contains(ruleKey(tool, input)) && !outside)
        return Decision::Allow;
    if (outside)
        return Decision::Ask;

    switch (tool.kind()) {
    case ToolKind::Read:
        return Decision::Allow;
    case ToolKind::Edit:
        return mode == QLatin1String("auto") ? Decision::Allow : Decision::Ask;
    case ToolKind::Execute:
    case ToolKind::Network:
        return Decision::Ask;
    }
    return Decision::Ask;
}

void PermissionService::allowForSession(const QString &sessionId, const ITool &tool,
                                        const QJsonObject &input)
{
    m_sessionRules[sessionId].insert(ruleKey(tool, input));
}

void PermissionService::forgetSession(const QString &sessionId)
{
    m_sessionRules.remove(sessionId);
}

} // namespace skyrix
