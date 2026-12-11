#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

namespace skyrix {

// QML access to Markdown parsing, code highlighting and the clipboard.
class MarkdownService : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    // style: { codeFg, codeBg, link, mono }
    Q_INVOKABLE QVariantList parse(const QString &markdown, const QVariantMap &style) const;
    // colors: { text, keyword, type, string, number, comment, function, punctuation, added, removed
    // }
    Q_INVOKABLE QString highlight(const QString &code, const QString &language,
                                  const QVariantMap &colors) const;
    Q_INVOKABLE QString languageName(const QString &language) const;
    // A file edit's patch (core/EditPatch) as the lines to show, in colour for the file's
    // language: [{k: " " | "+" | "-" | "gap" | "file", o, n (line numbers, 0 = none), html,
    // len (characters), text}].
    Q_INVOKABLE QVariantList patchRows(const QVariantList &patch, const QString &path,
                                       const QVariantMap &colors) const;
    Q_INVOKABLE void copy(const QString &text) const;
};

} // namespace skyrix
