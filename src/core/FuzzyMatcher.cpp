#include "core/FuzzyMatcher.h"

namespace skyrix {

namespace {
bool isWordStart(const QString &text, qsizetype i)
{
    if (i == 0)
        return true;
    const QChar prev = text.at(i - 1);
    const QChar cur = text.at(i);
    if (!prev.isLetterOrNumber())
        return true;
    return prev.isLower() && cur.isUpper(); // camelCase boundary
}
} // namespace

int fuzzyScore(const QString &pattern, const QString &text)
{
    if (pattern.isEmpty())
        return 0;
    if (pattern.size() > text.size())
        return -1;

    int score = 0;
    qsizetype ti = 0;
    qsizetype lastMatch = -2;
    for (qsizetype pi = 0; pi < pattern.size(); ++pi) {
        const QChar pc = pattern.at(pi).toLower();
        if (pc.isSpace())
            continue;
        bool found = false;
        for (; ti < text.size(); ++ti) {
            if (text.at(ti).toLower() != pc)
                continue;
            int bonus = 1;
            if (ti == lastMatch + 1)
                bonus += 5; // consecutive
            if (isWordStart(text, ti))
                bonus += 8;
            if (ti == 0)
                bonus += 4;
            score += bonus;
            lastMatch = ti;
            ++ti;
            found = true;
            break;
        }
        if (!found)
            return -1;
    }
    // Prefer shorter candidates for equal matches.
    score -= static_cast<int>(text.size() / 8);
    return score < 1 ? 1 : score;
}

} // namespace skyrix
