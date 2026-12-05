#pragma once

#include <QList>
#include <QString>

#include <optional>

namespace skyrix {

// Custom slash commands: Markdown prompt templates the user types as "/name args".
// Looked up in <project>/.skyrix/commands, <project>/.claude/commands (compatible with
// Claude Code) and the user's commands folder, in that order; the first name wins.
// Optional front matter: `description:` and `argument-hint:`.
struct SlashCommand {
    QString name; // file name without .md, lower case
    QString description;
    QString argumentHint;
    QString body; // the template, front matter removed
    QString path;
    QString scope; // project | user | plugin
};

QList<SlashCommand> slashCommands(const QString &projectRoot, const QString &userDir);
std::optional<SlashCommand> findSlashCommand(const QString &name, const QString &projectRoot,
                                             const QString &userDir);

// The prompt for `args`: $ARGUMENTS takes all of them, $1…$9 one word each; a template
// without placeholders gets the arguments appended on their own paragraph.
QString expandSlashCommand(const SlashCommand &command, const QString &args);

} // namespace skyrix
