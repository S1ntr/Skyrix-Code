#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace skyrix {

struct SyntaxColors {
    QString text, keyword, type, string, number, comment, function, punctuation, added, removed;
};

// Lightweight lexer-based highlighter for code blocks in chat. Covers the
// languages agents print most (C/C++, C#, Java, Go, Rust, Swift, Kotlin, JS/TS,
// QML, Python, Ruby, PHP, shell, PowerShell, SQL, JSON, YAML, TOML, HTML/XML,
// CSS, Markdown, diff). Unknown languages are escaped plain text.
// Returns rich-text HTML (no <pre>), newlines as <br/>, spaces preserved.
QString highlightCode(const QString &code, const QString &language, const SyntaxColors &colors);
// The same, line by line: one HTML string per line of `lines` (lexed together, so a string
// or comment over several lines keeps its colour on each).
QStringList highlightLines(const QStringList &lines, const QString &language,
                           const SyntaxColors &colors);

// A coloured run of source text. Text between tokens is plain.
struct SyntaxToken {
    enum Kind {
        Text,
        Keyword,
        Type,
        String,
        Number,
        Comment,
        Function,
        Punctuation,
        Added,
        Removed
    };
    int start = 0;
    int length = 0;
    Kind kind = Text;
};

// The same lexer as tokens, in order and not overlapping (editor highlighting).
QList<SyntaxToken> tokenize(const QString &code, const QString &language);
bool hasSyntax(const QString &language);

// Canonical display name for a fence tag, e.g. "ts" -> "TypeScript"; empty if unknown.
QString languageDisplayName(const QString &language);

} // namespace skyrix
