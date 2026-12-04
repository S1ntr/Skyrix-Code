#pragma once

#include <QObject>
#include <QStringList>

#include <memory>

namespace skyrix {

// Watches a folder and everything below it: ReadDirectoryChangesW on Windows (one
// handle for the whole tree), QFileSystemWatcher on every folder elsewhere.
// Reports relative paths that changed, batched, on the owner's thread. Inside
// .git only the index and HEAD count (git status changes).
class DirWatcher : public QObject {
    Q_OBJECT
public:
    explicit DirWatcher(QObject *parent = nullptr);
    ~DirWatcher() override;

    void setRoot(const QString &root); // empty stops watching
    QString root() const { return m_root; }

    // Whether a relative path is worth a refresh (tests).
    static bool relevant(const QString &relativePath);

signals:
    void changed(const QStringList &relativePaths);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
    QString m_root;
};

} // namespace skyrix
