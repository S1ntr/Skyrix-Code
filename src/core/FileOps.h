#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace skyrix {

// File operations of the Files panel. Paths are relative to the project root unless
// named "absolute"; every target stays inside the root (sources from outside may be
// copied in). Results carry the new relative paths, or an error for the user.
class FileOps {
public:
    // What an operation did, so it can be taken back.
    struct Change {
        enum Kind { Created, Moved, Trashed };
        Kind kind = Created;
        QString from; // Moved/Trashed: the original relative path
        QString to;   // Created/Moved: the relative path now; Trashed: where it lies in the trash
    };
    struct Result {
        QStringList paths;      // created/moved items, relative
        QString error;          // empty = ok
        QList<Change> changes;  // what happened (also before an error)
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

    // Takes `changes` back (in reverse order). Result.paths = the items that came back.
    Result undo(const QList<Change> &changes) const;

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
