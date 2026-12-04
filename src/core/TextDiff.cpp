#include "core/TextDiff.h"

#include <algorithm>
#include <vector>

namespace skyrix {

QStringList splitKeepEnds(const QString &text)
{
    QStringList out;
    qsizetype start = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] == QLatin1Char('\n')) {
            out << text.mid(start, i - start + 1);
            start = i + 1;
        }
    }
    if (start < text.size())
        out << text.mid(start);
    return out;
}

namespace {

QString stripEnd(QString s)
{
    while (s.endsWith(QLatin1Char('\n')) || s.endsWith(QLatin1Char('\r')))
        s.chop(1);
    return s;
}

enum class Op { Equal, Delete, Insert };

// Edit script for a[ab..ae) vs b[bb..be) by LCS dynamic programming.
void lcsScript(const QStringList &a, const QStringList &b, int ab, int ae, int bb, int be,
               std::vector<Op> &ops)
{
    const int n = ae - ab;
    const int m = be - bb;
    constexpr long long kMaxCells = 4'000'000;
    if (static_cast<long long>(n) * m > kMaxCells) {
        ops.insert(ops.end(), n, Op::Delete);
        ops.insert(ops.end(), m, Op::Insert);
        return;
    }
    std::vector<int> dp(static_cast<size_t>(n + 1) * (m + 1), 0);
    auto at = [&](int i, int j) -> int & { return dp[static_cast<size_t>(i) * (m + 1) + j]; };
    for (int i = n - 1; i >= 0; --i)
        for (int j = m - 1; j >= 0; --j)
            at(i, j) = a[ab + i] == b[bb + j] ? at(i + 1, j + 1) + 1
                                              : std::max(at(i + 1, j), at(i, j + 1));
    int i = 0, j = 0;
    while (i < n && j < m) {
        if (a[ab + i] == b[bb + j]) {
            ops.push_back(Op::Equal);
            ++i;
            ++j;
        } else if (at(i + 1, j) >= at(i, j + 1)) {
            ops.push_back(Op::Delete);
            ++i;
        } else {
            ops.push_back(Op::Insert);
            ++j;
        }
    }
    ops.insert(ops.end(), n - i, Op::Delete);
    ops.insert(ops.end(), m - j, Op::Insert);
}

} // namespace

QList<DiffHunk> diffHunks(const QString &before, const QString &after, int context)
{
    const QStringList a = splitKeepEnds(before);
    const QStringList b = splitKeepEnds(after);
    int pre = 0;
    while (pre < a.size() && pre < b.size() && a[pre] == b[pre])
        ++pre;
    int suf = 0;
    while (suf < a.size() - pre && suf < b.size() - pre &&
           a[a.size() - 1 - suf] == b[b.size() - 1 - suf])
        ++suf;

    std::vector<Op> ops(static_cast<size_t>(pre), Op::Equal);
    lcsScript(a, b, pre, int(a.size()) - suf, pre, int(b.size()) - suf, ops);
    ops.insert(ops.end(), static_cast<size_t>(suf), Op::Equal);

    // Positions of each op in a and b.
    struct Step {
        Op op;
        int ai;
        int bi;
    };
    std::vector<Step> steps;
    steps.reserve(ops.size());
    int ai = 0, bi = 0;
    for (Op op : ops) {
        steps.push_back({op, ai, bi});
        if (op != Op::Insert)
            ++ai;
        if (op != Op::Delete)
            ++bi;
    }

    QList<DiffHunk> hunks;
    size_t k = 0;
    while (k < steps.size()) {
        if (steps[k].op == Op::Equal) {
            ++k;
            continue;
        }
        // Extend the change region while the gap of equal lines is <= 2 * context.
        size_t first = k;
        size_t last = k;
        size_t scan = k;
        while (scan < steps.size()) {
            if (steps[scan].op != Op::Equal) {
                last = scan;
                ++scan;
                continue;
            }
            size_t run = scan;
            while (run < steps.size() && steps[run].op == Op::Equal)
                ++run;
            if (run < steps.size() && run - scan <= static_cast<size_t>(2 * context)) {
                scan = run;
                continue;
            }
            break;
        }
        const size_t from = first >= static_cast<size_t>(context) ? first - context : 0;
        const size_t to = std::min(steps.size(), last + 1 + context);
        DiffHunk h;
        h.oldStart = steps[from].ai;
        h.newStart = steps[from].bi;
        for (size_t s = from; s < to; ++s) {
            const Step &st = steps[s];
            if (st.op == Op::Equal) {
                h.oldLines << a[st.ai];
                h.newLines << b[st.bi];
                h.display << QStringLiteral("  ") + stripEnd(a[st.ai]);
            } else if (st.op == Op::Delete) {
                h.oldLines << a[st.ai];
                h.display << QStringLiteral("- ") + stripEnd(a[st.ai]);
                ++h.removed;
            } else {
                h.newLines << b[st.bi];
                h.display << QStringLiteral("+ ") + stripEnd(b[st.bi]);
                ++h.added;
            }
        }
        h.oldCount = int(h.oldLines.size());
        h.newCount = int(h.newLines.size());
        hunks << h;
        k = last + 1;
    }
    return hunks;
}

QString revertHunk(const QString &after, const DiffHunk &hunk, bool *ok)
{
    QStringList lines = splitKeepEnds(after);
    const bool matches = hunk.newStart + hunk.newCount <= lines.size() &&
                         lines.mid(hunk.newStart, hunk.newCount) == hunk.newLines;
    if (ok)
        *ok = matches;
    if (!matches)
        return after;
    QStringList out = lines.mid(0, hunk.newStart);
    out << hunk.oldLines;
    out << lines.mid(hunk.newStart + hunk.newCount);
    return out.join(QString());
}

} // namespace skyrix
