#pragma once

#include <QAbstractItemModel>
#include <QTimer>

#include <memory>
#include <vector>

#include "core/FileIndex.h"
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
    Q_INVOKABLE QString pathOf(const QModelIndex &index) const;
    Q_INVOKABLE QModelIndex indexOfPath(const QString &relativePath) const;
    Q_INVOKABLE QString absolutePath(const QString &relativePath) const;
    Q_INVOKABLE void copyPath(const QString &relativePath, bool absolute) const;
    Q_INVOKABLE void reveal(const QString &relativePath) const;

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
    int m_generation = 0;
    DirWatcher m_watcher; // the whole tree
    QTimer m_debounce;
};

} // namespace skyrix
