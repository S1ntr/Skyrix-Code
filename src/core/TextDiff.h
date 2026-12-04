#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace skyrix {

// One change region with context, unified-diff style. Line numbers are 0-based
// indexes into the split texts. `oldLines` / `newLines` keep their line endings,
// so reverting a hunk restores the file byte for byte.
struct DiffHunk {
    int oldStart = 0;
    int oldCount = 0;
    int newStart = 0;
    int newCount = 0;
    QStringList oldLines;
    QStringList newLines;
    QStringList display; // "  ctx" / "- old" / "+ new" without line endings
    int added = 0;
    int removed = 0;
};

// Line diff between two texts (LCS on the changed middle; very large middles
// fall back to one replace region). Hunks are merged when their context overlaps.
QList<DiffHunk> diffHunks(const QString &before, const QString &after, int context = 3);

// Undoes one hunk of `after` (a hunk from diffHunks(before, after)): its new lines
// are replaced by the old ones. Returns `after` unchanged when the hunk no longer
// matches (the file changed since).
QString revertHunk(const QString &after, const DiffHunk &hunk, bool *ok = nullptr);

// Splits keeping line endings ("a\r\n", "b\n", "c").
QStringList splitKeepEnds(const QString &text);

} // namespace skyrix
