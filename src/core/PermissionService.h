#pragma once

#include <QHash>
#include <QJsonArray>
#include <QSet>
#include <QString>
#include <QStringList>

#include "tools/Tool.h"

namespace skyrix {

// Decides whether a tool call may run, must be approved by the user, or is not
// allowed in the current permission mode. Modes (ids shared with the UI):
//   ask  – reads run; edits and commands need approval
//   auto – reads and edits inside the project run; commands need approval
//   plan – read-only; edits and commands are refused
//   full – everything runs without prompts
// Web search always runs; opening a web page asks per site in ask mode only.
// Anything touching files outside the project needs approval unless mode is full.
// "Allow for this session" approvals are remembered per session: per tool for
// reads/edits, per exact command for the shell.
//
// The user's rules (Settings → Permissions) come first: a matching deny rule refuses the
// call in every mode, Full auto included; a matching allow rule runs it without asking
// (Plan mode still only reads). A rule names a tool group or a tool and a pattern:
//   shell  – the command          edit – files written (project-relative paths)
//   read   – files read           web  – the site (host) of a page, or the search query
//   mcp    – MCP tools (the tool name)   or a tool's own name; "*" any tool
// In a pattern "*" matches any text (including "/"), "?" one character; empty = anything.
class PermissionService {
public:
    enum class Decision { Allow, Ask, Deny };
    struct Rule {
        QString action; // allow | deny
        QString tool;   // group, tool name or "*"
        QString pattern;
        bool operator==(const Rule &) const = default;
    };

    void setRules(const QList<Rule> &rules) { m_rules = rules; }
    const QList<Rule> &rules() const { return m_rules; }
    static QList<Rule> rulesFromJson(const QJsonArray &rules);
    static QJsonArray rulesToJson(const QList<Rule> &rules);
    // The first rule of `action` that matches the call (nullptr: none).
    const Rule *matchingRule(const QString &action, const ITool &tool, const QJsonObject &input,
                             const ToolContext &ctx) const;
    static bool matches(const Rule &rule, const ITool &tool, const QJsonObject &input,
                        const ToolContext &ctx);

    Decision decide(const QString &sessionId, const ITool &tool, const QJsonObject &input,
                    const ToolContext &ctx, const QString &mode) const;
    void allowForSession(const QString &sessionId, const ITool &tool, const QJsonObject &input);
    void forgetSession(const QString &sessionId);

    static QString ruleKey(const ITool &tool, const QJsonObject &input);

private:
    QHash<QString, QSet<QString>> m_sessionRules;
    QList<Rule> m_rules;
};

} // namespace skyrix
