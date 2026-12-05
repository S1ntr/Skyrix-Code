#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

namespace skyrix {

// Unpacks a skill archive (.tar.gz or .zip) in memory. Only regular files come out, with
// relative paths that stay inside the archive; links, absolute paths and ".." are refused,
// and so is anything past the limits. Blocking: call it off the UI thread for big archives.
struct ArchiveLimits {
    int maxFiles = 1000;
    qint64 maxBytes = 50 * 1024 * 1024; // unpacked
};

// Returns false with `error` set; `files` gets (path, contents) in archive order.
bool extractArchive(const QByteArray &data, QList<QPair<QString, QByteArray>> *files,
                    QString *error, ArchiveLimits limits = {});

// gzip → raw bytes (false past `maxBytes` or on corrupt data).
bool gunzip(const QByteArray &data, QByteArray *out, qint64 maxBytes);

} // namespace skyrix
