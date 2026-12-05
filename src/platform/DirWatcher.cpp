#include "platform/DirWatcher.h"

#include <QDir>
#include <QDirIterator>
#include <QFileSystemWatcher>
#include <QPointer>
#include <QTimer>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <thread>
#endif

namespace skyrix {

bool DirWatcher::relevant(const QString &rel)
{
    const QString p = QDir::fromNativeSeparators(rel);
    if (p == QLatin1String(".git") || p.startsWith(QLatin1String(".git/")))
        return p == QLatin1String(".git/index") || p == QLatin1String(".git/HEAD");
    return !p.isEmpty();
}

#ifdef Q_OS_WIN

struct DirWatcher::Impl {
    HANDLE dir = INVALID_HANDLE_VALUE;
    QString path; // native
    std::thread thread;
    std::atomic<bool> stop{false};

    HANDLE reopen() const
    {
        return CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), FILE_LIST_DIRECTORY,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    }

    ~Impl() { close(); }
    void close()
    {
        stop = true;
        if (dir != INVALID_HANDLE_VALUE)
            CancelIoEx(dir, nullptr);
        if (thread.joinable())
            thread.join();
        if (dir != INVALID_HANDLE_VALUE) {
            CloseHandle(dir);
            dir = INVALID_HANDLE_VALUE;
        }
        stop = false;
    }
};

DirWatcher::DirWatcher(QObject *parent) : QObject(parent), d(std::make_unique<Impl>()) {}
DirWatcher::~DirWatcher() = default;

void DirWatcher::setRoot(const QString &root)
{
    d->close();
    m_root = root.isEmpty() ? QString() : QDir::cleanPath(root);
    if (m_root.isEmpty())
        return;
    d->path = QDir::toNativeSeparators(m_root);
    d->dir = d->reopen();
    if (d->dir == INVALID_HANDLE_VALUE)
        return;
    QPointer<DirWatcher> self(this);
    Impl *impl = d.get();
    impl->thread = std::thread([impl, self] {
        alignas(DWORD) char buf[64 * 1024];
        while (!impl->stop) {
            DWORD bytes = 0;
            const BOOL ok =
                ReadDirectoryChangesW(impl->dir, buf, sizeof(buf), TRUE,
                                      FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                          FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE,
                                      &bytes, nullptr, nullptr);
            if (impl->stop)
                break;
            if (!ok) {
                // The handle failed (folder moved, network, too many changes): open it again
                // after a moment and let the tree refresh once, never stop watching silently.
                if (self)
                    QMetaObject::invokeMethod(
                        self.data(),
                        [self] {
                            if (self)
                                emit self->changed({QStringLiteral("*")});
                        },
                        Qt::QueuedConnection);
                for (int i = 0; i < 20 && !impl->stop; ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                if (impl->stop)
                    break;
                const HANDLE again = impl->reopen();
                if (again == INVALID_HANDLE_VALUE)
                    continue;
                CloseHandle(impl->dir);
                impl->dir = again;
                continue;
            }
            QStringList paths;
            if (bytes == 0) {
                paths << QStringLiteral("*"); // overflow: something changed
            } else {
                auto *info = reinterpret_cast<FILE_NOTIFY_INFORMATION *>(buf);
                for (;;) {
                    const QString rel = QString::fromWCharArray(
                        info->FileName, int(info->FileNameLength / sizeof(WCHAR)));
                    if (relevant(rel))
                        paths << QDir::fromNativeSeparators(rel);
                    if (!info->NextEntryOffset)
                        break;
                    info = reinterpret_cast<FILE_NOTIFY_INFORMATION *>(
                        reinterpret_cast<char *>(info) + info->NextEntryOffset);
                }
            }
            if (!paths.isEmpty() && self)
                QMetaObject::invokeMethod(
                    self.data(),
                    [self, paths] {
                        if (self)
                            emit self->changed(paths);
                    },
                    Qt::QueuedConnection);
        }
    });
}

#else

struct DirWatcher::Impl {
    QFileSystemWatcher watcher;
};

namespace {
void addTree(QFileSystemWatcher &w, const QString &root)
{
    static const QStringList skip{".git", "node_modules", "build", "dist", ".venv", "target"};
    QStringList dirs{root};
    QDirIterator it(root, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext() && dirs.size() < 4000) {
        const QString p = it.next();
        bool skipped = false;
        for (const QString &s : skip)
            skipped = skipped || p.contains(QLatin1Char('/') + s + QLatin1Char('/')) ||
                      p.endsWith(QLatin1Char('/') + s);
        if (!skipped)
            dirs << p;
    }
    w.addPaths(dirs);
    if (QFileInfo::exists(root + QStringLiteral("/.git/index")))
        w.addPath(root + QStringLiteral("/.git/index"));
}
} // namespace

DirWatcher::DirWatcher(QObject *parent) : QObject(parent), d(std::make_unique<Impl>())
{
    auto report = [this](const QString &path) {
        const QString rel = QDir(m_root).relativeFilePath(path);
        if (relevant(rel) || rel == QLatin1String("."))
            emit changed({rel});
        // New folders get watched too.
        if (QFileInfo(path).isDir())
            addTree(d->watcher, path);
    };
    connect(&d->watcher, &QFileSystemWatcher::directoryChanged, this, report);
    connect(&d->watcher, &QFileSystemWatcher::fileChanged, this, report);
}
DirWatcher::~DirWatcher() = default;

void DirWatcher::setRoot(const QString &root)
{
    if (!d->watcher.directories().isEmpty())
        d->watcher.removePaths(d->watcher.directories());
    if (!d->watcher.files().isEmpty())
        d->watcher.removePaths(d->watcher.files());
    m_root = root.isEmpty() ? QString() : QDir::cleanPath(root);
    if (!m_root.isEmpty())
        addTree(d->watcher, m_root);
}

#endif

} // namespace skyrix
