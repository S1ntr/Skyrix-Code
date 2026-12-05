#include "core/PermissionService.h"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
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

QList<PermissionService::Rule> PermissionService::rulesFromJson(const QJsonArray &rules)
{
    QList<Rule> out;
    for (const auto &v : rules) {
        const QJsonObject o = v.toObject();
        const QString action = o.value("action").toString();
        if (action != QLatin1String("allow") && action != QLatin1String("deny"))
            continue;
        out.append({action, o.value("tool").toString(QStringLiteral("*")).trimmed(),
                    o.value("pattern").toString().trimmed()});
    }
    return out;
}

QJsonArray PermissionService::rulesToJson(const QList<Rule> &rules)
{
    QJsonArray out;
    for (const Rule &r : rules)
        out.append(QJsonObject{{"action", r.action}, {"tool", r.tool}, {"pattern", r.pattern}});
    return out;
}

namespace {

bool wildcard(const QString &pattern, const QString &text)
{
    if (pattern.isEmpty() || pattern == QLatin1String("*"))
        return true;
    QString re;
    for (const QChar c : pattern)
        re += c == u'*'   ? QStringLiteral(".*")
              : c == u'?' ? QStringLiteral(".")
                          : QRegularExpression::escape(QString(c));
    return QRegularExpression(QRegularExpression::anchoredPattern(re),
                              QRegularExpression::CaseInsensitiveOption)
        .match(text)
        .hasMatch();
}

QString groupOf(const ITool &tool)
{
    if (tool.name().startsWith(QLatin1String("mcp_")) || tool.name().contains(QLatin1String("__")))
        return QStringLiteral("mcp");
    switch (tool.kind()) {
    case ToolKind::Execute:
        return QStringLiteral("shell");
    case ToolKind::Edit:
        return QStringLiteral("edit");
    case ToolKind::Network:
        return QStringLiteral("web");
    case ToolKind::Read:
        return QStringLiteral("read");
    }
    return {};
}

} // namespace

bool PermissionService::matches(const Rule &rule, const ITool &tool, const QJsonObject &input,
                                const ToolContext &ctx)
{
    const QString group = groupOf(tool);
    if (rule.tool != QLatin1String("*") && rule.tool.compare(group, Qt::CaseInsensitive) != 0 &&
        rule.tool.compare(tool.name(), Qt::CaseInsensitive) != 0)
        return false;
    if (rule.pattern.isEmpty() || rule.pattern == QLatin1String("*"))
        return true;
    // What the pattern is matched against: the command, the site, the files, the tool.
    if (tool.kind() == ToolKind::Execute)
        return wildcard(rule.pattern, input.value("command").toString().trimmed());
    if (tool.kind() == ToolKind::Network)
        return wildcard(rule.pattern, input.contains("url")
                                          ? QUrl(input.value("url").toString()).host()
                                          : input.value("query").toString());
    if (group == QLatin1String("mcp"))
        return wildcard(rule.pattern, tool.name());
    const QStringList paths = tool.paths(input, ctx);
    if (paths.isEmpty())
        return false;
    const QDir root(ctx.projectRoot);
    for (const QString &p : paths) {
        const QString rel = QDir::fromNativeSeparators(
            isInsideProject(ctx, p) ? root.relativeFilePath(p) : QDir::cleanPath(p));
        if (!wildcard(rule.pattern, rel))
            return false; // every file the call touches
    }
    return true;
}

const PermissionService::Rule *PermissionService::matchingRule(const QString &action,
                                                               const ITool &tool,
                                                               const QJsonObject &input,
                                                               const ToolContext &ctx) const
{
    for (const Rule &r : m_rules)
        if (r.action == action && matches(r, tool, input, ctx))
            return &r;
    return nullptr;
}

PermissionService::Decision PermissionService::decide(const QString &sessionId, const ITool &tool,
                                                      const QJsonObject &input,
                                                      const ToolContext &ctx,
                                                      const QString &mode) const
{
    // The user's rules: deny wins everywhere.
    if (matchingRule(QStringLiteral("deny"), tool, input, ctx))
        return Decision::Deny;
    if (mode == QLatin1String("full"))
        return Decision::Allow;
    // An allow rule runs it without asking; Plan mode still changes nothing.
    const bool changes = tool.kind() == ToolKind::Edit || tool.kind() == ToolKind::Execute;
    if (!(mode == QLatin1String("plan") && changes) &&
        matchingRule(QStringLiteral("allow"), tool, input, ctx))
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
