#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace skyrix {

// Subagents: Markdown files with front matter, compatible with Claude Code's
// `.claude/agents/*.md`:
//
//   ---
//   name: code-reviewer
//   description: Reviews a diff for bugs. Use after a change.
//   tools: Read, Grep, Glob        (optional; all tools when missing)
//   model: sonnet                  (optional: inherit | sonnet | opus | haiku | fable | a model id)
//   ---
//   You are a senior reviewer…     (the subagent's system prompt)
//
// Looked up in <project>/.skyrix/agents, <project>/.claude/agents and the user's agents
// folder, in that order; the first of a name wins. Two built-in agents come last.
struct AgentDef {
    QString name; // lower case, a-z 0-9 '-'
    QString description;
    QStringList tools; // as written (Claude Code or native names); empty = all
    QString model;     // "" = the main agent's model
    QString prompt;
    QString path;  // "" for a built-in agent
    QString scope; // project | user | builtin
};

QList<AgentDef> agentDefinitions(const QString &projectRoot, const QString &userDir);
std::optional<AgentDef> findAgent(const QString &name, const QString &projectRoot,
                                  const QString &userDir);
// Parses one file; nullopt without a valid name and description.
std::optional<AgentDef> parseAgentFile(const QString &text, const QString &fileName);

// The native tool names a definition's `tools` stands for (Claude Code names mapped:
// Read → read_file, Bash → shell + shell_output + shell_kill, …). Empty = all tools.
QStringList nativeToolNames(const QStringList &tools);

// Claude Code's --agents object for the definitions it does not read itself (not
// .claude/agents, not the built-in ones): {"name": {"description", "prompt", "tools"?,
// "model"?}}. Empty when there are none.
QByteArray claudeAgentsJson(const QList<AgentDef> &agents);

// The system prompt section listing the agents the main agent can delegate to.
QString agentsPromptSection(const QList<AgentDef> &agents);

} // namespace skyrix
