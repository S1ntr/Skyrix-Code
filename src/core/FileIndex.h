#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

namespace skyrix {

// Files of a project folder, as the explorer shows them.
struct FileScan {
    QString root;
    QStringList files;              // relative, '/' separated, sorted
    QStringList dirs;               // folders with no listed file below (empty ones), relative
    QHash<QString, QString> status; // relative path → git status: M, A, D, R, U (untracked), C
    bool git = false;               // listed by git (respects .gitignore)
    bool truncated = false;         // fallback walk stopped at its limit
};

class IFileIndex {
public:
    virtual ~IFileIndex() = default;
    // Asynchronous; `done` runs on the caller's thread, once.
    virtual void scan(const QString &root, std::function<void(const FileScan &)> done) = 0;
};

// git ls-files (tracked + untracked, .gitignore respected) and git status; a folder
// that is not a repository is walked directly, skipping heavy folders, on a thread of its
// own (tens of thousands of files take seconds on a busy disk). Asking for another folder
// cuts a walk still going short: its `done` then gets what was found so far.
class GitFileIndex : public QObject, public IFileIndex {
    Q_OBJECT
public:
    explicit GitFileIndex(QObject *parent = nullptr);
    ~GitFileIndex() override;
    void scan(const QString &root, std::function<void(const FileScan &)> done) override;

    // Parsers (tests).
    static QStringList parseLsFiles(const QByteArray &nulSeparated);
    static QHash<QString, QString> parseStatus(const QByteArray &porcelainV1Z);
    static FileScan walk(const QString &root, int limit, const std::atomic_bool *stop = nullptr);
    // Of `dirs`, those no file of `files` lies in (they would not show otherwise).
    static QStringList emptyDirs(const QStringList &dirs, const QStringList &files);

    void setGitExecutable(const QString &path) { m_git = path; }

private:
    void walkAside(const QString &root, std::function<void(const FileScan &)> done);

    QString m_git;
    QString m_walkRoot;
    std::shared_ptr<std::atomic_bool> m_walkStop; // the latest walk's
};

} // namespace skyrix
