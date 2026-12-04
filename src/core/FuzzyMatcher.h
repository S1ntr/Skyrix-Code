#pragma once

#include <QString>

namespace skyrix {

// Subsequence fuzzy matching for command palette / quick open.
// Returns -1 when `pattern` is not a (case-insensitive) subsequence of `text`;
// otherwise a score where higher is better. Empty pattern matches everything with score 0.
int fuzzyScore(const QString &pattern, const QString &text);

} // namespace skyrix
