#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace skyrix {

// A file edit as the transcript shows it: the changed regions of the file, each
//   {oldStart, newStart, lines: [" context", "-removed", "+added"]}
// with 1-based line numbers (Claude Code's structuredPatch). A new file is one region of
// "+" lines with oldStart 0. A region may carry "file" (a patch over several files) and
// "approx": true (numbers counted within the edited text, not the file: hidden).
// Long patches are cut: the last region then carries "more" = the lines left out.

// The edit from the file's text before to after, with `context` lines around changes.
QJsonArray editPatch(const QString &before, const QString &after, int context = 3);

// A unified diff ("--- a/x", "+++ b/x", "@@ -1,3 +1,4 @@", lines), one or several files.
QJsonArray patchFromUnifiedDiff(const QString &diff);

// An official CLI's file edit (Claude Code's Write / Edit / MultiEdit, Codex's
// apply_patch): from what it reported (`reported`: Claude Code's tool_use_result with
// structuredPatch and type), else from the call's input. Empty for other tools.
QJsonArray cliEditPatch(const QString &name, const QJsonObject &input,
                        const QJsonObject &reported = {});

// What of Claude Code's tool_use_result is kept with the call: {type, structuredPatch}.
QJsonObject reportedEdit(const QJsonObject &toolUseResult);

// One line to show: a context, added or removed line with its numbers (0 = none), a gap
// between regions, or a file's name (a patch over several files).
struct PatchRow {
    enum Kind { Context, Added, Removed, Gap, File };
    Kind kind = Context;
    int oldLine = 0;
    int newLine = 0;
    QString text;
};
QList<PatchRow> patchRows(const QJsonArray &patch);

constexpr int kMaxPatchLines = 4000;

} // namespace skyrix
