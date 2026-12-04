#pragma once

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

// Canonical display name for a fence tag, e.g. "ts" -> "TypeScript"; empty if unknown.
QString languageDisplayName(const QString &language);

} // namespace skyrix
