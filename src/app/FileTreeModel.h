#pragma once

#include <QAbstractItemModel>
#include <QElapsedTimer>
#include <QTimer>
#include <QUrl>

#include <memory>
#include <vector>

#include "core/FileIndex.h"
#include "core/FileOps.h"
#include "platform/DirWatcher.h"

namespace skyrix {

// Side panel → Files: the project tree with git status. Folders first, then files,
// case-insensitive. QML never touches the file system; it asks this model.
class FileTreeModel : public QAbstractItemModel {
    Q_OBJECT
    Q_PROPERTY(QString root READ root WRITE setRoot NOTIFY rootChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool git READ git NOTIFY stateChanged)
    Q_PROPERTY(bool truncated READ truncated NOTIFY stateChanged)
    Q_PROPERTY(int fileCount READ fileCount NOTIFY stateChanged)
    Q_PROPERTY(int changedCount READ changedCount NOTIFY stateChanged)
    // Something to paste: our own cut/copy, or files on the system clipboard.
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY clipboardChanged)
    // The last file operation can be taken back (undo()).
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoChanged)

public:
    enum Role { PathRole = Qt::UserRole + 1, IconRole, StatusRole, IsDirRole, ChangedRole };

    explicit FileTreeModel(IFileIndex *index, QObject *parent = nullptr);
    ~FileTreeModel() override;

    QString root() const { return m_root; }
    void setRoot(const QString &root);
    bool loading() const { return m_loading; }
    bool git() const { return m_scan.git; }
    bool truncated() const { return m_scan.truncated; }
    int fileCount() const { return int(m_scan.files.size()); }
    int changedCount() const { return int(m_scan.status.size()); }

    Q_INVOKABLE void refresh();
    // Debounced refresh (any change under the root, finished agent turns).
    Q_INVOKABLE void refreshSoon();
    // While paused (Skyrix is not the active app) changes only wait: one refresh catches up.
    void setPaused(bool paused);
    Q_INVOKABLE QString pathOf(const QModelIndex &index) const;
    Q_INVOKABLE QModelIndex indexOfPath(const QString &relativePath) const;
    Q_INVOKABLE QString absolutePath(const QString &relativePath) const;
    Q_INVOKABLE void copyPath(const QString &relativePath, bool absolute) const;
    Q_INVOKABLE void reveal(const QString &relativePath) const;

    // File operations (FileOps). Each reports failures through failed(), and the
    // items it created or moved through done() so the view can select them.
    Q_INVOKABLE void createFile(const QString &folder, const QString &name);
    Q_INVOKABLE void createFolder(const QString &folder, const QString &name);
    Q_INVOKABLE void rename(const QString &path, const QString &newName);
    Q_INVOKABLE void duplicate(const QStringList &paths);
    // Takes back the last operation (create, rename, move, copy, delete from the trash).
    Q_INVOKABLE void undo();
    bool canUndo() const { return !m_undo.empty(); }
    Q_INVOKABLE void remove(const QStringList &paths);
    Q_INVOKABLE void move(const QStringList &paths, const QString &folder);
    Q_INVOKABLE void copy(const QStringList &paths, const QString &folder);
    // A drop: URLs of the project move (copy with `copy`), anything else is copied in.
    Q_INVOKABLE void drop(const QList<QUrl> &urls, const QString &folder, bool copy);
    // Clipboard: also put on the system clipboard as files (paste in Explorer/Finder).
    Q_INVOKABLE void toClipboard(const QStringList &paths, bool cut);
    Q_INVOKABLE void paste(const QString &folder);
    bool canPaste() const;
    // file:// URLs of items, for dragging them out of the app.
    Q_INVOKABLE QList<QUrl> urlsOf(const QStringList &paths) const;
    // "@" mentions: files and folders matching `query` (fuzzy; empty = changed files, then the
    // top level) as [{path, name, dir, isDir, status}], and the valid @mentions of a text
    // as [{start, length, path, isDir}].
    Q_INVOKABLE QVariantList search(const QString &query, int limit = 12) const;
    Q_INVOKABLE QVariantList mentionsIn(const QString &text) const;
    // Finds `text` (case-insensitive, literal) in the project's files on a worker thread;
    // answers with contentFound(text, hits): [{path, line, text, start, length}], at most
    // kMaxContentHits lines. A newer search makes older answers stale (not sent).
    Q_INVOKABLE void findInFiles(const QString &text);
    static constexpr int kMaxContentHits = 300;
    static QVariantList findIn(const QString &root, const QStringList &files, const QString &text,
                               int limit);
    // Icon of a file by its name: file-image, file-code, file-text or file.
    static QString iconFor(const QString &fileName);
    // The folder an item lives in ("" = root); a folder is its own.
    Q_INVOKABLE QString folderOf(const QString &path) const;

    // Applies a scan (tests call it directly).
    void apply(const FileScan &scan);

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    bool hasChildren(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void rootChanged();
    void stateChanged();
    void clipboardChanged();
    void undoChanged();
    void failed(const QString &message);
    void done(const QStringList &paths);
    void contentFound(const QString &text, const QVariantList &hits);

private:
    struct Node {
        QString name;
        QString path; // relative
        bool dir = false;
        QString status; // own (files) or "changed below" marker for folders
        Node *parent = nullptr;
        std::vector<std::unique_ptr<Node>> children;
        int row = 0;
    };
    Node *nodeOf(const QModelIndex &index) const;
    void build(const FileScan &scan);
    void watch();

    IFileIndex *m_index;
    QString m_root;
    FileScan m_scan;
    std::unique_ptr<Node> m_tree;
    QHash<QString, Node *> m_byPath;
    bool m_loading = false;
    bool m_rescan = false;    // changes came in during the running scan
    bool m_rescanNow = false; // …and one of them was asked for (refresh())
    bool m_paused = false;
    bool m_missed = false; // changes came in while paused
    // How long after one scan started the next may: each scan runs git three times, so a
    // folder that keeps changing (a build, a download) is read less and less often.
    int m_gapMs = 100;
    int m_restMs = 0; // after a scan that took long
    int m_generation = 0;
    int m_contentSearch = 0;
    DirWatcher m_watcher; // the whole tree
    QTimer m_debounce;
    // Since the last refresh started: a change refreshes at once, a burst of them (a build,
    // a git checkout) once more right after instead of a scan per event.
    QElapsedTimer m_lastRefresh;
    QStringList m_clip; // relative paths of our own cut/copy
    bool m_cut = false;
    void report(const FileOps::Result &r);
    void remember(const FileOps::Result &r);
    std::vector<QList<FileOps::Change>> m_undo;
};

} // namespace skyrix
