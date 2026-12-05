#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTimer>

#include "core/SyntaxHighlighter.h"

namespace skyrix {

// Colours an editable QTextDocument with the chat's lexer. The whole text is tokenized
// (multi-line comments and strings come out right) and the colours of every line are set
// in one pass, then the document reports one change: a text view lays the text out once.
// (QSyntaxHighlighter reports every line separately, and a Qt Quick text edit re-measures
// the whole document for each: thousands of lines froze the UI for many seconds.)
// A new text is coloured on the next event-loop turn, edits after they settle.
class DocumentHighlighter : public QObject {
    Q_OBJECT
public:
    explicit DocumentHighlighter(QTextDocument *document);

    static constexpr int kMaxChars = 2 * 1024 * 1024;

    void setLanguage(const QString &language);
    // Keys as SyntaxColors: text, keyword, type, string, number, comment, function,
    // punctuation, added, removed.
    void setColors(const QHash<QString, QColor> &colors);
    // Tokenizes and colours now (tests; the editor schedules it).
    void retokenize();
    // Marks (e.g. every match of a search) drawn behind the text: sorted start offsets,
    // all `length` long. Empty clears them.
    void setMarks(const QList<int> &starts, int length, const QColor &background);

private:
    void apply();
    void applySlice();
    static constexpr int kSliceLines = 300;
    QTextCharFormat formatFor(SyntaxToken::Kind kind) const;

    QPointer<QTextDocument> m_document;
    QString m_language;
    QHash<QString, QColor> m_colors;
    QList<SyntaxToken> m_tokens; // absolute positions in the document
    QList<int> m_marks;          // sorted start offsets
    int m_markLength = 0;
    QColor m_markColor;
    qsizetype m_markAt = 0; // first mark that may reach the next line
    QTimer m_settle;
    QTimer m_slice;
    int m_applyFrom = 0;     // next line to colour
    qsizetype m_tokenAt = 0; // first token that may reach it
    bool m_applying = false;
    bool m_scheduled = false;
};

} // namespace skyrix
