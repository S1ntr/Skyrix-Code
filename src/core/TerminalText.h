#pragma once

#include <QList>
#include <QString>

namespace skyrix {

class VtScreen;
struct VtLine;

// What the terminal shows, as text: for searching and for finding links. Columns are
// cell columns (a wide character takes two), so results map straight onto the grid.
namespace terminaltext {

struct LineText {
    QString text;
    QList<int> columns; // cell column of each UTF-16 unit of `text`
};
LineText lineText(const VtLine &line);

struct Match {
    int line = 0;   // absolute line (scrollback first, then the screen)
    int column = 0; // first cell
    int length = 0; // cells
    bool operator==(const Match &o) const
    {
        return line == o.line && column == o.column && length == o.length;
    }
};
// Every occurrence of `query` (case-insensitive unless it has a capital letter, like
// editors' smart case), oldest first, at most `limit`.
QList<Match> find(const VtScreen &screen, const QString &query, int limit = 5000);

struct Link {
    int start = 0;  // index in the line's text
    int length = 0; // UTF-16 units
    bool url = false;
    QString target; // the URL, or the path as written
    int line = 0;   // path:line[:column], 0 when not given
    int column = 0;
};
// URLs (http, https, file) and file paths with an optional :line[:column] or (line,column)
// in a line of output: "src/main.cpp:42:7", "C:\a\b.txt(12,3)", "./build.sh", "/etc/hosts".
// A path is only a candidate; the caller checks that the file exists.
QList<Link> links(const QString &text);

} // namespace terminaltext
} // namespace skyrix
