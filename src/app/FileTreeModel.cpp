#include "app/FileTreeModel.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPointer>
#include <QUrl>

#include <algorithm>
#include <functional>

namespace skyrix {

FileTreeModel::FileTreeModel(IFileIndex *index, QObject *parent)
    : QAbstractItemModel(parent), m_index(index), m_tree(std::make_unique<Node>())
{
    m_tree->dir = true;
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(400);
    connect(&m_debounce, &QTimer::timeout, this, &FileTreeModel::refresh);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &FileTreeModel::refreshSoon);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &FileTreeModel::refreshSoon);
}

FileTreeModel::~FileTreeModel() = default;

void FileTreeModel::setRoot(const QString &root)
{
    const QString clean = root.isEmpty() ? QString() : QDir::cleanPath(root);
    if (clean == m_root)
        return;
    m_root = clean;
    emit rootChanged();
    apply(FileScan{});
    refresh();
}

void FileTreeModel::refresh()
{
    if (m_root.isEmpty() || !m_index)
        return;
    const int generation = ++m_generation;
    m_loading = true;
    emit stateChanged();
    QPointer<FileTreeModel> self(this);
    m_index->scan(m_root, [self, generation](const FileScan &scan) {
        if (!self || generation != self->m_generation)
            return; // a newer scan (or another project) won
        self->m_loading = false;
        self->apply(scan);
        self->watch();
    });
}

void FileTreeModel::refreshSoon() { m_debounce.start(); }

void FileTreeModel::watch()
{
    // The root folder and git's index catch most changes; deeper edits come with
    // finished agent turns and manual refresh.
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (m_root.isEmpty())
        return;
    m_watcher.addPath(m_root);
    const QString gitIndex = m_root + QStringLiteral("/.git/index");
    if (QFileInfo::exists(gitIndex))
        m_watcher.addPath(gitIndex);
}

void FileTreeModel::apply(const FileScan &scan)
{
    const bool same = scan.files == m_scan.files && scan.status == m_scan.status &&
                      scan.git == m_scan.git && scan.truncated == m_scan.truncated &&
                      scan.root == m_scan.root;
    if (!same) {
        beginResetModel();
        m_scan = scan;
        build(scan);
        endResetModel();
    }
    emit stateChanged();
}

void FileTreeModel::build(const FileScan &scan)
{
    m_tree = std::make_unique<Node>();
    m_tree->dir = true;
    m_byPath.clear();
    for (const QString &file : scan.files) {
        Node *at = m_tree.get();
        const QStringList parts = file.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QString path;
        for (qsizetype i = 0; i < parts.size(); ++i) {
            path += (path.isEmpty() ? QString() : QStringLiteral("/")) + parts[i];
            const bool leaf = i == parts.size() - 1;
            Node *next = m_byPath.value(path);
            if (!next) {
                auto n = std::make_unique<Node>();
                n->name = parts[i];
                n->path = path;
                n->dir = !leaf;
                n->parent = at;
                next = n.get();
                at->children.push_back(std::move(n));
                m_byPath.insert(path, next);
            }
            at = next;
        }
    }
    // Status on files; folders show that something below changed.
    for (auto it = scan.status.cbegin(); it != scan.status.cend(); ++it) {
        Node *n = m_byPath.value(it.key());
        if (n && !n->dir)
            n->status = it.value();
        for (Node *p = n ? n->parent : nullptr; p && p != m_tree.get(); p = p->parent)
            p->status = QStringLiteral("*");
        if (n && n->dir) // untracked folder
            n->status = it.value();
    }
    std::function<void(Node *)> sortRec = [&](Node *n) {
        std::sort(n->children.begin(), n->children.end(), [](const auto &a, const auto &b) {
            if (a->dir != b->dir)
                return a->dir;
            return a->name.compare(b->name, Qt::CaseInsensitive) < 0;
        });
        for (size_t i = 0; i < n->children.size(); ++i) {
            n->children[i]->row = int(i);
            sortRec(n->children[i].get());
        }
    };
    sortRec(m_tree.get());
}

FileTreeModel::Node *FileTreeModel::nodeOf(const QModelIndex &index) const
{
    return index.isValid() ? static_cast<Node *>(index.internalPointer()) : m_tree.get();
}

QModelIndex FileTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    const Node *p = nodeOf(parent);
    if (column != 0 || row < 0 || size_t(row) >= p->children.size())
        return {};
    return createIndex(row, 0, p->children[size_t(row)].get());
}

QModelIndex FileTreeModel::parent(const QModelIndex &child) const
{
    const Node *n = child.isValid() ? nodeOf(child) : nullptr;
    if (!n || !n->parent || n->parent == m_tree.get())
        return {};
    return createIndex(n->parent->row, 0, n->parent);
}

int FileTreeModel::rowCount(const QModelIndex &parent) const
{
    if (parent.column() > 0)
        return 0;
    return int(nodeOf(parent)->children.size());
}

int FileTreeModel::columnCount(const QModelIndex &) const { return 1; }

bool FileTreeModel::hasChildren(const QModelIndex &parent) const
{
    return !nodeOf(parent)->children.empty();
}

QVariant FileTreeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};
    const Node *n = nodeOf(index);
    switch (role) {
    case Qt::DisplayRole:
        return n->name;
    case PathRole:
        return n->path;
    case IconRole:
        return n->dir ? QStringLiteral("folder") : QStringLiteral("file");
    case StatusRole:
        return n->status;
    case IsDirRole:
        return n->dir;
    case ChangedRole:
        return !n->status.isEmpty();
    default:
        return {};
    }
}

QHash<int, QByteArray> FileTreeModel::roleNames() const
{
    return {{Qt::DisplayRole, "display"}, {PathRole, "path"},   {IconRole, "iconName"},
            {StatusRole, "status"},       {IsDirRole, "isDir"}, {ChangedRole, "changed"}};
}

QString FileTreeModel::pathOf(const QModelIndex &index) const
{
    return index.isValid() ? nodeOf(index)->path : QString();
}

QModelIndex FileTreeModel::indexOfPath(const QString &relativePath) const
{
    const Node *n = m_byPath.value(relativePath);
    return n ? createIndex(n->row, 0, const_cast<Node *>(n)) : QModelIndex();
}

QString FileTreeModel::absolutePath(const QString &relativePath) const
{
    return QDir::toNativeSeparators(QDir(m_root).absoluteFilePath(relativePath));
}

void FileTreeModel::copyPath(const QString &relativePath, bool absolute) const
{
    if (QClipboard *c = QGuiApplication::clipboard())
        c->setText(absolute ? absolutePath(relativePath) : relativePath);
}

void FileTreeModel::reveal(const QString &relativePath) const
{
    const QFileInfo fi(QDir(m_root).absoluteFilePath(relativePath));
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.isDir() ? fi.filePath() : fi.absolutePath()));
}

} // namespace skyrix
