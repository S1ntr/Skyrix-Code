#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>

namespace skyrix {

// Hooks: shell commands the user configures to run at points of the agent's work, in
// Claude Code's format (settings.json):
//
//   {"hooks": {"PreToolUse": [{"matcher": "Bash|Edit",
//                              "hooks": [{"type": "command", "command": "…", "timeout": 30}]}]}}
//
// Read from <project>/.skyrix/settings.json, <project>/.claude/settings.json,
// <project>/.claude/settings.local.json and the user's settings.json. A hook gets the event
// as JSON on stdin; exit code 2 blocks (stderr is the reason), exit 0 may print JSON
// ({"decision": "block", "reason": …}, hookSpecificOutput.permissionDecision, …) or, for
// UserPromptSubmit / SessionStart, text that is added to the conversation.

struct HookCommand {
    // PreToolUse | PostToolUse | UserPromptSubmit | Stop | SessionStart | Notification
    QString event;
    QString matcher; // tool names, a regular expression ("" or "*" = all); tool events only
    QString command;
    int timeoutSec = 60;
    QString scope;              // project | user | plugin
    QString file;               // the settings file it came from
    QMap<QString, QString> env; // extra environment (a plugin's CLAUDE_PLUGIN_ROOT, …)
};

QStringList hookEvents();
QList<HookCommand> parseHooks(const QJsonObject &settings, const QString &scope,
                              const QString &file);
// All hooks for a project, project files first.
QList<HookCommand> loadHooks(const QString &projectRoot, const QString &userSettingsFile);
// The hooks an official CLI does not read itself, in Claude Code's settings format again
// ({"hooks": {event: [{matcher, hooks: [{type: command, command, timeout}]}]}}), for its
// --settings: everything but the project's .claude files. Empty when there are none.
QJsonObject hooksSettingsForCli(const QList<HookCommand> &hooks, const QString &projectRoot);
// A fingerprint of the project's own hooks: approving them approves exactly these.
QString hooksFingerprint(const QList<HookCommand> &hooks);
bool hookMatches(const HookCommand &hook, const QString &event, const QString &toolName);

// Claude Code's names for the native tools (hooks written for it match Skyrix's tools):
// shell → Bash, edit_file → Edit, read_file → Read, …; others keep their name.
QString hookToolName(const QString &nativeName);
// The input as Claude Code's tool would have it (path → file_path, …), native keys kept.
QJsonObject hookToolInput(const QString &nativeName, const QJsonObject &input);

struct HookOutcome {
    bool block = false; // stop what is happening; `reason` says why
    QString reason;
    QString decision; // PreToolUse: allow | deny | ask | "" (no say)
    QString context;  // text for the model (UserPromptSubmit, SessionStart, PostToolUse)
    QString error;    // the hook failed (not a block): shown as a notice
};
// What one hook's run means for `event`.
HookOutcome interpretHook(const QString &event, int exitCode, const QByteArray &out,
                          const QByteArray &err, bool timedOut);
// Several hooks of one event: a block or deny wins, then ask, then allow; contexts join.
HookOutcome combineHooks(const QList<HookOutcome> &outcomes);

} // namespace skyrix
