#pragma once

#include <QHash>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTimer>

#include "core/SyntaxHighlighter.h"

namespace skyrix {

// Colours an editable QTextDocument with the chat's lexer. The whole text is
// tokenized after edits settle (multi-line comments and strings come out right);
// lines repaint from the last tokens meanwhile. Large files stay plain.
class DocumentHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    explicit DocumentHighlighter(QTextDocument *document);

    static constexpr int kMaxChars = 512 * 1024;

    void setLanguage(const QString &language);
    // Keys as SyntaxColors: text, keyword, type, string, number, comment, function,
    // punctuation, added, removed.
    void setColors(const QHash<QString, QColor> &colors);
    // Tokenizes now (tests; the editor waits for edits to settle).
    void retokenize();

protected:
    void highlightBlock(const QString &text) override;

private:
    QTextCharFormat formatFor(SyntaxToken::Kind kind) const;

    QString m_language;
    QHash<QString, QColor> m_colors;
    QList<SyntaxToken> m_tokens; // absolute positions in the document
    QTimer m_settle;
    bool m_applying = false;
};

} // namespace skyrix
