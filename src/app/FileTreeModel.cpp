#include "app/FileTreeModel.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QUrl>

#include <algorithm>

#include "core/FuzzyMatcher.h"
#include "core/Mentions.h"
#include <functional>

namespace skyrix {

namespace {
constexpr int kMinRefreshGapMs = 100;
constexpr int kMaxRefreshGapMs = 3000;
// A slow scan (a big folder without git) rests this many times as long as it took.
constexpr int kScanRest = 5;
constexpr int kMaxRestMs = 60000;
} // namespace

FileTreeModel::FileTreeModel(IFileIndex *index, QObject *parent)
    : QAbstractItemModel(parent), m_index(index), m_tree(std::make_unique<Node>())
{
    m_tree->dir = true;
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &FileTreeModel::refreshSoon);
    connect(&m_watcher, &DirWatcher::changed, this, &FileTreeModel::refreshSoon);
    if (QClipboard *c = QGuiApplication::clipboard())
        connect(c, &QClipboard::dataChanged, this, &FileTreeModel::clipboardChanged);
}

FileTreeModel::~FileTreeModel() = default;

QString FileTreeModel::iconFor(const QString &fileName)
{
    static const QSet<QString> images{"png", "jpg", "jpeg", "gif", "webp", "svg", "ico", "bmp"};
    static const QSet<QString> text{"md", "markdown", "txt", "rst", "log", "adoc"};
    static const QSet<QString> code{
        "c",     "cc",   "cpp",   "cxx",   "h",   "hh",     "hpp",  "m",   "mm",     "qml",  "js",
        "jsx",   "ts",   "tsx",   "mjs",   "cjs", "py",     "rs",   "go",  "java",   "kt",   "kts",
        "cs",    "rb",   "php",   "swift", "sh",  "bash",   "zsh",  "ps1", "psm1",   "cmd",  "bat",
        "cmake", "json", "jsonc", "yaml",  "yml", "toml",   "ini",  "xml", "html",   "htm",  "css",
        "scss",  "less", "sql",   "lua",   "vue", "svelte", "dart", "zig", "gradle", "proto"};
    const QString ext = QFileInfo(fileName).suffix().toLower();
    if (images.contains(ext))
        return QStringLiteral("file-image");
    if (code.contains(ext) || fileName == QLatin1String("CMakeLists.txt") ||
        fileName == QLatin1String("Makefile") || fileName == QLatin1String("Dockerfile"))
        return QStringLiteral("file-code");
    if (text.contains(ext))
        return QStringLiteral("file-text");
    return QStringLiteral("file");
}

QVariantList FileTreeModel::findIn(const QString &root, const QStringList &files,
                                   const QString &text, int limit)
{
    QVariantList out;
    const QString needle = text;
    if (needle.isEmpty())
        return out;
    for (const QString &rel : files) {
        QFile f(QDir(root).filePath(rel));
        if (f.size() > 2 * 1024 * 1024 || !f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray bytes = f.readAll();
        if (bytes.left(8192).contains('\0'))
            continue; // binary
        const QString content = QString::fromUtf8(bytes);
        if (!content.contains(needle, Qt::CaseInsensitive))
            continue;
        const QStringList lines = content.split(QLatin1Char('\n'));
        for (qsizetype i = 0; i < lines.size(); ++i) {
            QString line = lines[i];
            if (line.endsWith(QLatin1Char('\r')))
                line.chop(1);
            const qsizetype at = line.indexOf(needle, 0, Qt::CaseInsensitive);
            if (at < 0)
                continue;
            // Long lines: a window around the match.
            qsizetype from = 0;
            if (line.size() > 200) {
                from = std::max<qsizetype>(0, at - 60);
                line = line.mid(from, 200);
            }
            // Indentation is dropped (never past the match).
            qsizetype trim = 0;
            while (trim < at - from && line.at(trim).isSpace())
                ++trim;
            out.append(QVariantMap{{"path", rel},
                                   {"iconName", iconFor(rel.section(QLatin1Char('/'), -1))},
                                   {"line", int(i + 1)},
                                   {"text", line.mid(trim)},
                                   {"start", int(at - from - trim)},
                                   {"length", int(needle.size())}});
            if (out.size() >= limit)
                return out;
        }
    }
    return out;
}

void FileTreeModel::findInFiles(const QString &text)
{
    const int search = ++m_contentSearch;
    if (text.trimmed().isEmpty() || m_root.isEmpty()) {
        emit contentFound(text, {});
        return;
    }
    // The project's own files (git list: ignored files stay out), off the UI thread.
    QPointer<FileTreeModel> self(this);
    QThread *worker = QThread::create([self, search, root = m_root, files = m_scan.files, text] {
        const QVariantList hits = findIn(root, files, text, kMaxContentHits);
        QMetaObject::invokeMethod(
            qApp,
            [self, search, text, hits] {
                if (self && search == self->m_contentSearch)
                    emit self->contentFound(text, hits);
            },
            Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start(QThread::LowPriority);
}

void FileTreeModel::setRoot(const QString &root)
{
    const QString clean = root.isEmpty() ? QString() : QDir::cleanPath(root);
    if (clean == m_root)
        return;
    m_root = clean;
    m_loading = false; // a scan of the previous folder no longer counts
    m_rescan = m_rescanNow = false;
    m_gapMs = kMinRefreshGapMs;
    m_restMs = 0;
    m_undo.clear();
    emit undoChanged();
    emit rootChanged();
    apply(FileScan{});
    refresh();
}

void FileTreeModel::refresh()
{
    if (m_root.isEmpty() || !m_index)
        return;
    m_debounce.stop();
    if (m_loading) {
        // One scan at a time: a long one is not thrown away by the next change (the tree would
        // never update in a folder that keeps changing); the next starts as soon as it is in.
        m_rescan = m_rescanNow = true;
        return;
    }
    m_lastRefresh.start();
    const int generation = ++m_generation;
    m_loading = true;
    emit stateChanged();
    QPointer<FileTreeModel> self(this);
    m_index->scan(m_root, [self, generation](const FileScan &scan) {
        if (!self || generation != self->m_generation)
            return; // another project meanwhile
        self->m_loading = false;
        self->m_restMs =
            int(std::min<qint64>(self->m_lastRefresh.elapsed() * kScanRest, kMaxRestMs));
        self->apply(scan);
        self->watch();
        const bool now = std::exchange(self->m_rescanNow, false);
        if (std::exchange(self->m_rescan, false)) {
            if (now)
                self->refresh();
            else
                self->refreshSoon();
        }
    });
}

void FileTreeModel::refreshSoon()
{
    // Live: the first change refreshes at once; more changes within the next moment join one
    // more refresh after it (never waiting for the folder to be quiet). Changes that do not
    // stop are followed at a growing distance, up to kMaxRefreshGapMs.
    if (m_paused) {
        m_missed = true;
        return;
    }
    if (m_loading) {
        m_rescan = true;
        return;
    }
    if (m_debounce.isActive())
        return;
    const qint64 since = m_lastRefresh.isValid() ? m_lastRefresh.elapsed() : kMaxRefreshGapMs * 3;
    if (since > 2 * m_gapMs + 1000)
        m_gapMs = kMinRefreshGapMs; // it was quiet meanwhile
    // A quick scan does not count: only one that takes a while is spaced by its own length.
    const int gap = m_restMs > kMaxRefreshGapMs ? m_restMs : m_gapMs;
    if (since < gap) {
        m_debounce.start(int(gap - since));
        return;
    }
    m_gapMs = std::min(m_gapMs * 2, kMaxRefreshGapMs);
    refresh();
}

void FileTreeModel::setPaused(bool paused)
{
    m_paused = paused;
    if (!paused && std::exchange(m_missed, false))
        refreshSoon();
}

void FileTreeModel::watch()
{
    if (m_watcher.root() != m_root)
        m_watcher.setRoot(m_root);
}

void FileTreeModel::apply(const FileScan &scan)
{
    const bool same = scan.files == m_scan.files && scan.dirs == m_scan.dirs &&
                      scan.status == m_scan.status && scan.git == m_scan.git &&
                      scan.truncated == m_scan.truncated && scan.root == m_scan.root;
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
    // Empty folders: no file brings them in.
    for (const QString &dir : scan.dirs) {
        Node *at = m_tree.get();
        QString path;
        for (const QString &part : dir.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
            path += (path.isEmpty() ? QString() : QStringLiteral("/")) + part;
            Node *next = m_byPath.value(path);
            if (!next) {
                auto n = std::make_unique<Node>();
                n->name = part;
                n->path = path;
                n->dir = true;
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
        return n->dir ? QStringLiteral("folder") : iconFor(n->name);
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

// --- File operations ---------------------------------------------------------------

namespace skyrix {

void FileTreeModel::remember(const FileOps::Result &r)
{
    if (r.changes.isEmpty())
        return;
    m_undo.push_back(r.changes);
    if (m_undo.size() > 50)
        m_undo.erase(m_undo.begin());
    emit undoChanged();
}

void FileTreeModel::undo()
{
    if (m_undo.empty())
        return;
    const QList<FileOps::Change> last = m_undo.back();
    m_undo.pop_back();
    emit undoChanged();
    const FileOps::Result r = FileOps(m_root).undo(last);
    if (!r.ok())
        emit failed(r.error);
    if (!r.paths.isEmpty())
        emit done(r.paths);
    refreshSoon();
}

void FileTreeModel::report(const FileOps::Result &r)
{
    remember(r);
    if (!r.ok())
        emit failed(r.error);
    if (!r.paths.isEmpty())
        emit done(r.paths);
    refreshSoon();
}

void FileTreeModel::createFile(const QString &folder, const QString &name)
{
    report(FileOps(m_root).createFile(folder, name));
}

void FileTreeModel::createFolder(const QString &folder, const QString &name)
{
    report(FileOps(m_root).createFolder(folder, name));
}

void FileTreeModel::rename(const QString &path, const QString &newName)
{
    report(FileOps(m_root).rename(path, newName));
}

void FileTreeModel::duplicate(const QStringList &paths)
{
    FileOps::Result all;
    for (const QString &p : paths) {
        const FileOps::Result r = FileOps(m_root).duplicate(p);
        all.paths << r.paths;
        all.changes << r.changes;
        if (!r.ok()) {
            all.error = r.error;
            break;
        }
    }
    report(all);
}

void FileTreeModel::remove(const QStringList &paths)
{
    const FileOps::Result r = FileOps(m_root).remove(paths);
    remember(r);
    if (!r.ok())
        emit failed(r.error);
    refreshSoon();
}

void FileTreeModel::move(const QStringList &paths, const QString &folder)
{
    report(FileOps(m_root).move(paths, folder));
}

void FileTreeModel::copy(const QStringList &paths, const QString &folder)
{
    report(FileOps(m_root).copy(paths, folder));
}

void FileTreeModel::drop(const QList<QUrl> &urls, const QString &folder, bool copyItems)
{
    const FileOps ops(m_root);
    QStringList ours, outside;
    for (const QUrl &u : urls) {
        if (!u.isLocalFile())
            continue;
        const QString abs = QDir::cleanPath(u.toLocalFile());
        if (ops.inside(abs))
            ours << QDir(m_root).relativeFilePath(abs);
        else
            outside << abs;
    }
    if (!ours.isEmpty())
        report(copyItems ? ops.copy(ours, folder) : ops.move(ours, folder));
    if (!outside.isEmpty())
        report(ops.import(outside, folder));
}

QList<QUrl> FileTreeModel::urlsOf(const QStringList &paths) const
{
    QList<QUrl> out;
    for (const QString &p : paths)
        out << QUrl::fromLocalFile(QDir(m_root).absoluteFilePath(p));
    return out;
}

QString FileTreeModel::folderOf(const QString &path) const
{
    if (path.isEmpty())
        return {};
    const Node *n = m_byPath.value(path);
    if (n && n->dir)
        return path;
    const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? QString() : path.left(slash);
}

void FileTreeModel::toClipboard(const QStringList &paths, bool cut)
{
    m_clip = paths;
    m_cut = cut;
    if (QClipboard *c = QGuiApplication::clipboard()) {
        auto *mime = new QMimeData;
        mime->setUrls(urlsOf(paths));
        mime->setText(paths.join(QLatin1Char('\n')));
        c->setMimeData(mime);
    }
    emit clipboardChanged();
}

bool FileTreeModel::canPaste() const
{
    const QClipboard *c = QGuiApplication::clipboard();
    return !m_clip.isEmpty() || (c && c->mimeData() && c->mimeData()->hasUrls());
}

void FileTreeModel::paste(const QString &folder)
{
    const QClipboard *c = QGuiApplication::clipboard();
    const QMimeData *mime = c ? c->mimeData() : nullptr;
    // Our own cut/copy while the system clipboard still holds it; else files copied elsewhere.
    const bool ours = !m_clip.isEmpty() && mime && mime->urls() == urlsOf(m_clip);
    if (ours) {
        if (m_cut) {
            report(FileOps(m_root).move(m_clip, folder));
            m_clip.clear(); // a cut moves once
            emit clipboardChanged();
        } else {
            report(FileOps(m_root).copy(m_clip, folder));
        }
        return;
    }
    if (mime && mime->hasUrls())
        drop(mime->urls(), folder, true);
}

QVariantList FileTreeModel::search(const QString &query, int limit) const
{
    struct Hit {
        const Node *node;
        int score;
    };
    QList<Hit> hits;
    const QString q = query.trimmed().replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (q.isEmpty()) {
        // Nothing typed: what changed, then the top level.
        for (auto it = m_byPath.cbegin(); it != m_byPath.cend(); ++it)
            if (!it.value()->dir && !it.value()->status.isEmpty())
                hits.append({it.value(), 1000 - int(it.key().size())});
        for (const auto &c : m_tree->children)
            hits.append({c.get(), 500 - c->row});
    } else {
        const bool path = q.contains(QLatin1Char('/'));
        for (auto it = m_byPath.cbegin(); it != m_byPath.cend(); ++it) {
            const Node *n = it.value();
            const int byName = fuzzyScore(q, n->name);
            const int byPath = byName >= 0 || path || true ? fuzzyScore(q, n->path) : -1;
            if (byName < 0 && byPath < 0)
                continue;
            int score = std::max(byName >= 0 ? byName * 3 : -1, byPath);
            if (n->name.startsWith(q, Qt::CaseInsensitive))
                score += 60;
            score -= int(n->path.size()) / 4; // shorter paths first
            if (!n->dir && !n->status.isEmpty())
                score += 6;
            hits.append({n, score});
        }
    }
    std::sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) {
        return a.score != b.score ? a.score > b.score : a.node->path < b.node->path;
    });
    QVariantList out;
    for (const Hit &h : std::as_const(hits)) {
        if (out.size() >= limit)
            break;
        const qsizetype slash = h.node->path.lastIndexOf(QLatin1Char('/'));
        out.append(QVariantMap{
            {"path", h.node->path},
            {"name", h.node->name},
            {"dir", slash < 0 ? QString() : h.node->path.left(slash)},
            {"isDir", h.node->dir},
            {"status", h.node->dir ? QString() : h.node->status},
            {"iconName", h.node->dir ? QStringLiteral("folder") : iconFor(h.node->name)}});
    }
    return out;
}

QVariantList FileTreeModel::mentionsIn(const QString &text) const
{
    QVariantList out;
    if (!text.contains(QLatin1Char('@')))
        return out;
    const auto refs =
        parseMentions(text, [this](const QString &p) { return m_byPath.contains(p); });
    for (const MentionRef &r : refs) {
        const Node *n = m_byPath.value(r.path);
        out.append(QVariantMap{
            {"start", r.start}, {"length", r.length}, {"path", r.path}, {"isDir", n && n->dir}});
    }
    return out;
}

} // namespace skyrix
