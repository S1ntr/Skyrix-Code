#pragma once

#include <QHash>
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
class PermissionService {
public:
    enum class Decision { Allow, Ask, Deny };

    Decision decide(const QString &sessionId, const ITool &tool, const QJsonObject &input,
                    const ToolContext &ctx, const QString &mode) const;
    void allowForSession(const QString &sessionId, const ITool &tool, const QJsonObject &input);
    void forgetSession(const QString &sessionId);

    static QString ruleKey(const ITool &tool, const QJsonObject &input);

private:
    QHash<QString, QSet<QString>> m_sessionRules;
};

} // namespace skyrix
