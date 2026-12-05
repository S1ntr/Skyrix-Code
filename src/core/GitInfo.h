#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace skyrix {

// The state of a project's git working tree, from `git status --porcelain=v1 -b -z`
// and `git diff --numstat HEAD -z` (both machine formats, stable across git versions).
struct GitFileChange {
    QString path;
    QString status; // one letter: M modified, A added, D deleted, R renamed, U conflict, ? new
    int added = -1; // lines; -1 = unknown (binary, or a new file not counted yet)
    int removed = -1;
    bool staged = false;
};

struct GitSummary {
    bool isRepo = false;
    QString branch;   // "" when detached
    QString upstream; // "origin/main", "" without one
    int ahead = 0;
    int behind = 0;
    QList<GitFileChange> files;
    int added = 0; // sum over the files with known counts
    int removed = 0;
};

// Parses `git status --porcelain=v1 -b -z` output.
GitSummary parseGitStatus(const QByteArray &porcelainZ);
// Adds line counts from `git diff --numstat HEAD -z` to the summary's files.
void applyNumstat(GitSummary &summary, const QByteArray &numstatZ);

// The agent's git tools as plain text: status lines, a short summary line.
QString describeGitSummary(const GitSummary &s);

} // namespace skyrix
