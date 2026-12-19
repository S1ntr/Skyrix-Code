#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

namespace skyrix {

// How a tool call reads in the transcript: an action in words ("Read", "Ran", "Searched
// the web") and what it acted on. Covers the native tools and the official CLIs' tools
// (Claude Code), so a row never shows a raw tool id such as "ToolSearch select:WebSearch".
struct ToolLabel {
    QString done;      // "Ran"
    QString live;      // "Running"
    bool code = false; // the target is code (a command, a pattern): set in mono
};

// An MCP call some agents (Antigravity) report wrapped, its input being
// {"ServerName": "skyrix", "ToolName": "browser_click", "Arguments": {...}}: becomes
// mcp__skyrix__browser_click with the arguments as its input. False (nothing changed) for
// any other call.
bool unwrapMcpCall(QString *name, QJsonObject *input);

// The label of a tool by name; an unknown tool keeps its name.
ToolLabel toolLabel(const QString &name);

// A tool's name as people read it: "mcp__skyrix__todo" → "Skyrix To-do",
// "mcp__skyrix__session_title" → "Skyrix Title", "WebSearch" → "Web search",
// "mcp__github__create_issue" → "github › create issue".
QString toolDisplayName(const QString &name);

// What an official CLI's tool call acted on, from its input ("" when nothing to show).
// A file inside `projectRoot` shows relative to it ("src/main.cpp"), not as a long absolute path.
QString cliToolTarget(const QString &name, const QJsonObject &input,
                      const QString &projectRoot = {});

// A call's title as one line of its row: line breaks and runs of spaces become one space
// ("D=x; mkdir \"$D\"\n echo ok" → "D=x; mkdir \"$D\" echo ok"), cut to `max` characters
// with "…" so a huge heredoc never lays out as one long line.
QString oneLineTitle(const QString &title, int max = 240);

// Lines an official CLI's edit adds and removes, from its input, as a status ("+3 −1");
// "" for other tools.
QString cliEditMeta(const QString &name, const QJsonObject &input);

// A write that replaced a file that was there already (it reads as an edit, "Edited"), from
// the call's result: Skyrix's own "Updated …", Claude Code's "… has been updated …". A write
// that created the file stays "Wrote".
bool writeReplacedFile(const QString &tool, const QString &result);

// The label of a finished call, given its result: a write over an existing file is "Edited".
QString doneLabel(const QString &tool, const QString &result);

// "+12 −3" → 12, 3. False for any other status.
bool parseDiffMeta(const QString &meta, int *added, int *removed);

// A run of the agent's work (thinking, tool calls) folded into one line once a message
// follows it: "Read 3 files, ran 2 commands, edited 1 file", and the lines changed.
struct WorkStep {
    QString tool;  // "" for a thought
    QString title; // what the call acted on (counts distinct files)
    QString meta;
    bool failed = false;
    bool replaced = false; // a write over an existing file: counts as an edit
};
struct WorkSummary {
    QString text;
    int added = 0;
    int removed = 0;
    int failed = 0;
};
WorkSummary summarizeWork(const QList<WorkStep> &steps);

} // namespace skyrix
