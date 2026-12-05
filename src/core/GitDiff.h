#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace skyrix {

// One line of a diff hunk: ' ' context, '+' added, '-' removed. Numbers are 1-based,
// 0 where the line has no side (an added line has no old number).
struct GitDiffLine {
    char sign = ' ';
    QString text;
    int oldNo = 0;
    int newNo = 0;
};

struct GitDiffHunk {
    int oldStart = 0; // 1-based, as in the "@@ -a,b +c,d @@" header
    int oldCount = 0;
    int newStart = 0;
    int newCount = 0;
    QString section; // the function or heading git shows after the second "@@"
    QList<GitDiffLine> lines;
};

// One file of `git diff`: its path (the new one for a rename), how it changed and its hunks.
struct GitDiffFile {
    QString path;
    QString oldPath; // set for a rename or copy
    QString status;  // M modified, A added, D deleted, R renamed, ? new (untracked)
    bool binary = false;
    int added = 0;
    int removed = 0;
    QList<GitDiffHunk> hunks;
};

// Parses `git diff --no-color --no-ext-diff --src-prefix=a/ --dst-prefix=b/` output
// (unified format, any context size). Mode-only changes come out with no hunks.
QList<GitDiffFile> parseGitDiff(const QByteArray &diff);

// A new file that git does not track yet, as a diff of only added lines. `text` empty with
// `binary` set marks a file that is not shown line by line.
GitDiffFile untrackedFileDiff(const QString &path, const QString &text, bool binary);

} // namespace skyrix
