#pragma once

#include <QList>
#include <QString>

#include <functional>

namespace skyrix {

// "@path" references to project files and folders in a chat message:
//   @src/main.cpp   @src/main.cpp:10-20   @src/   @"my folder/a b.txt"
// A token only counts when the path exists (`exists` decides), so "@mention me" or an
// e-mail address stay plain text. Trailing punctuation ("see @a.txt.") is not part of it.
struct MentionRef {
    QString path; // relative, '/' separated, no trailing slash
    int from = 0; // optional line range (1-based, inclusive); 0 = whole file
    int to = 0;
    int start = 0;  // position of the "@" in the text
    int length = 0; // length of the whole token
    bool quoted = false;
};

QList<MentionRef> parseMentions(const QString &text,
                                const std::function<bool(const QString &)> &exists);
// How a path is written into the text after the "@" ("a b.txt" → "\"a b.txt\"").
QString mentionToken(const QString &path);

// What the agent gets for a mention.
struct MentionAttachment {
    QString path;
    bool dir = false;
    int from = 0, to = 0;
    QString content; // file text (the range), or the folder listing
    QString note;    // why there is no or partial content
    // <file path="…" lines="…">…</file> or <directory path="…">…</directory>
    QString block() const;
};

struct MentionLimits {
    qint64 perFile = qint64(256) * 1024;
    qint64 total = qint64(640) * 1024;
    int dirEntries = 300;
};

// Limits that leave room in a model's context window (tokens; 0 = unknown, the defaults):
// mentions take at most about a quarter of it (~4 bytes a token).
MentionLimits mentionLimitsFor(qint64 contextWindow);

// Resolves the mentions of `text` against `root` (only items inside it; links that leave
// it are ignored) and reads them. Duplicates are merged.
QList<MentionAttachment> buildAttachments(const QString &root, const QString &text,
                                          const MentionLimits &limits = {});

} // namespace skyrix
