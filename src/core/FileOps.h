#pragma once

#include <QString>
#include <QStringList>

namespace skyrix {

// File operations of the Files panel. Paths are relative to the project root unless
// named "absolute"; every target stays inside the root (sources from outside may be
// copied in). Results carry the new relative paths, or an error for the user.
class FileOps {
public:
    struct Result {
        QStringList paths; // created/moved items, relative
        QString error;     // empty = ok
        bool ok() const { return error.isEmpty(); }
    };

    explicit FileOps(QString root);

    Result createFile(const QString &folder, const QString &name) const;
    Result createFolder(const QString &folder, const QString &name) const;
    Result rename(const QString &path, const QString &newName) const;
    // Copies into `folder`; same-named items get " copy", " copy 2", ...
    Result copy(const QStringList &paths, const QString &folder) const;
    Result move(const QStringList &paths, const QString &folder) const;
    Result duplicate(const QString &path) const;
    // Moves to the system trash (deleted for good only where there is none).
    Result remove(const QStringList &paths) const;
    // Copies files or folders from anywhere (a drop, the system clipboard) into `folder`.
    Result import(const QStringList &absolutePaths, const QString &folder) const;

    QString absolute(const QString &relativePath) const;
    bool inside(const QString &absolutePath) const;
    static bool validName(const QString &name);
    // "a.txt" → "a copy.txt", "a copy 2.txt", ... free in `absoluteFolder`.
    static QString freeName(const QString &absoluteFolder, const QString &name);

private:
    static bool copyRecursively(const QString &from, const QString &to);
    QString relative(const QString &absolutePath) const;

    QString m_root;
};

} // namespace skyrix
