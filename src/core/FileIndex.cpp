#include "core/FileIndex.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <filesystem>
#include <memory>

namespace skyrix {

namespace {

constexpr int kWalkLimit = 20000;

QString statusLetter(char x, char y)
{
    if (x == '?' && y == '?')
        return QStringLiteral("U");
    if (x == 'U' || y == 'U' || (x == 'A' && y == 'A') || (x == 'D' && y == 'D'))
        return QStringLiteral("C"); // conflict
    const char c = x != ' ' ? x : y;
    switch (c) {
    case 'M':
    case 'T':
        return QStringLiteral("M");
    case 'A':
        return QStringLiteral("A");
    case 'D':
        return QStringLiteral("D");
    case 'R':
    case 'C':
        return QStringLiteral("R");
    default:
        return {};
    }
}

// Names go over as the system has them: std's own conversion throws on an invalid one.
std::filesystem::path nativePath(const QString &path)
{
#ifdef Q_OS_WIN
    QString p = QDir::toNativeSeparators(path);
    if (p.size() > 2 && p.at(1) == QLatin1Char(':')) // paths over 260 characters too
        p.prepend(QStringLiteral("\\\\?\\"));
    return p.toStdWString();
#else
    return QFile::encodeName(path).toStdString();
#endif
}

QString nameOf(const std::filesystem::path &path)
{
#ifdef Q_OS_WIN
    return QString::fromStdWString(path.filename().native());
#else
    return QFile::decodeName(path.filename().native().c_str());
#endif
}

} // namespace

GitFileIndex::GitFileIndex(QObject *parent) : QObject(parent)
{
    m_git = QStandardPaths::findExecutable(QStringLiteral("git"));
}

GitFileIndex::~GitFileIndex()
{
    if (m_walkStop)
        *m_walkStop = true;
}

QStringList GitFileIndex::parseLsFiles(const QByteArray &data)
{
    QStringList out;
    for (const QByteArray &part : data.split('\0'))
        if (!part.isEmpty())
            out << QString::fromUtf8(part);
    out.removeDuplicates();
    std::sort(out.begin(), out.end());
    return out;
}

QHash<QString, QString> GitFileIndex::parseStatus(const QByteArray &data)
{
    // "XY path\0" entries; renames and copies carry the original path as the next entry.
    QHash<QString, QString> out;
    const QList<QByteArray> parts = data.split('\0');
    for (qsizetype i = 0; i < parts.size(); ++i) {
        const QByteArray &e = parts[i];
        if (e.size() < 4)
            continue;
        const char x = e[0];
        const char y = e[1];
        QString path = QString::fromUtf8(e.mid(3));
        if (x == 'R' || x == 'C')
            ++i; // skip the source path
        const QString s = statusLetter(x, y);
        if (s.isEmpty())
            continue;
        // An untracked folder is reported as "dir/".
        if (path.endsWith(QLatin1Char('/')))
            path.chop(1);
        out.insert(path, s);
    }
    return out;
}

QStringList GitFileIndex::emptyDirs(const QStringList &dirs, const QStringList &files)
{
    QSet<QString> implied; // every folder some file lies in
    for (const QString &f : files)
        for (qsizetype i = f.indexOf(QLatin1Char('/')); i > 0;
             i = f.indexOf(QLatin1Char('/'), i + 1))
            implied.insert(f.left(i));
    QStringList out;
    for (QString d : dirs) {
        if (d.endsWith(QLatin1Char('/')))
            d.chop(1);
        if (!d.isEmpty() && !implied.contains(d))
            out << d;
    }
    out.removeDuplicates();
    std::sort(out.begin(), out.end());
    return out;
}

FileScan GitFileIndex::walk(const QString &root, int limit, const std::atomic_bool *stop)
{
    static const QStringList skip{".git", "node_modules", "build",  "dist",  "out", ".venv",
                                  "venv", "__pycache__",  "target", ".idea", ".vs", ".cache"};
    static const QSet<QString> skipped(skip.cbegin(), skip.cend());
    namespace fs = std::filesystem;
    FileScan scan;
    scan.root = QDir::cleanPath(root);
    // The listing itself says what an entry is. (QDirIterator asked the disk again about every
    // one of them, which made a big folder take seconds.)
    QStringList dirs{QString()}; // relative, breadth first
    for (qsizetype i = 0; i < dirs.size() && !scan.truncated; ++i) {
        const QString prefix = dirs.at(i).isEmpty() ? QString() : dirs.at(i) + QLatin1Char('/');
        std::error_code ec;
        fs::directory_iterator it(nativePath(scan.root + QLatin1Char('/') + dirs.at(i)),
                                  fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
            if (stop && *stop) {
                scan.truncated = true;
                break;
            }
            const QString name = nameOf(it->path());
            std::error_code typeError;
            const fs::file_type type = it->symlink_status(typeError).type();
            if (type == fs::file_type::directory) {
                if (!skipped.contains(name))
                    dirs << prefix + name;
                continue;
            }
            // A link to a folder (or a Windows junction) can lead back up: not followed.
            if (type != fs::file_type::regular && it->is_directory(typeError))
                continue;
            scan.files << prefix + name;
            if (scan.files.size() >= limit) {
                scan.truncated = true;
                break;
            }
        }
    }
    dirs.removeFirst(); // the folder itself
    std::sort(scan.files.begin(), scan.files.end());
    if (!scan.truncated)
        scan.dirs = emptyDirs(dirs, scan.files);
    return scan;
}

void GitFileIndex::walkAside(const QString &root, std::function<void(const FileScan &)> done)
{
    m_walkRoot = root;
    m_walkStop = std::make_shared<std::atomic_bool>(false);
    QPointer<GitFileIndex> self(this);
    QThread *worker = QThread::create([self, root, done = std::move(done), stop = m_walkStop] {
        FileScan scan = walk(root, kWalkLimit, stop.get());
        QMetaObject::invokeMethod(
            qApp,
            [self, done, scan = std::move(scan)] {
                if (self)
                    done(scan);
            },
            Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start(QThread::LowPriority);
}

void GitFileIndex::scan(const QString &root, std::function<void(const FileScan &)> done)
{
    const QString cleanRoot = QDir::cleanPath(root);
    if (m_walkStop && m_walkRoot != cleanRoot)
        *m_walkStop = true; // nobody waits for the previous folder any more
    auto fallback = [this, cleanRoot, done] { walkAside(cleanRoot, done); };
    if (m_git.isEmpty() || !QDir(cleanRoot).exists()) {
        fallback();
        return;
    }
    // ls-files, then status; both in the project folder.
    auto *ls = new QProcess(this);
    ls->setWorkingDirectory(cleanRoot);
    ls->setProgram(m_git);
    ls->setArguments({"-c", "core.quotepath=off", "ls-files", "-z", "--cached", "--others",
                      "--exclude-standard"});
    const QString git = m_git;
    QPointer<GitFileIndex> self(this);
    connect(ls, &QProcess::finished, this, [ls, cleanRoot, git, done, fallback, self](int code) {
        ls->deleteLater();
        if (!self)
            return;
        if (code != 0) {
            fallback(); // not a repository
            return;
        }
        auto scan = std::make_shared<FileScan>();
        scan->root = cleanRoot;
        scan->git = true;
        scan->files = parseLsFiles(ls->readAllStandardOutput());
        auto *dirsProc = new QProcess(self);
        dirsProc->setWorkingDirectory(cleanRoot);
        dirsProc->setProgram(git);
        dirsProc->setArguments({"-c", "core.quotepath=off", "ls-files", "-z", "--others",
                                "--directory", "--exclude-standard"});
        auto status = [scan, cleanRoot, git, done, self] {
            if (!self)
                return done(*scan);
            auto *st = new QProcess(self);
            st->setWorkingDirectory(cleanRoot);
            st->setProgram(git);
            // No index refresh: writing .git/index would wake the watcher again.
            st->setArguments({"--no-optional-locks", "-c", "core.quotepath=off", "status",
                              "--porcelain=v1", "-z"});
            QObject::connect(st, &QProcess::finished, st, [st, scan, done](int c) {
                st->deleteLater();
                if (c == 0)
                    scan->status = parseStatus(st->readAllStandardOutput());
                done(*scan);
            });
            QObject::connect(st, &QProcess::errorOccurred, st,
                             [st, scan, done](QProcess::ProcessError e) {
                                 if (e != QProcess::FailedToStart)
                                     return;
                                 st->deleteLater();
                                 done(*scan);
                             });
            st->start();
        };
        QObject::connect(dirsProc, &QProcess::finished, dirsProc, [dirsProc, scan, status](int c) {
            dirsProc->deleteLater();
            if (c == 0) {
                QStringList dirs;
                for (const QString &e : parseLsFiles(dirsProc->readAllStandardOutput()))
                    if (e.endsWith(QLatin1Char('/')))
                        dirs << e;
                scan->dirs = emptyDirs(dirs, scan->files);
            }
            status();
        });
        QObject::connect(dirsProc, &QProcess::errorOccurred, dirsProc,
                         [dirsProc, status](QProcess::ProcessError e) {
                             if (e != QProcess::FailedToStart)
                                 return;
                             dirsProc->deleteLater();
                             status();
                         });
        dirsProc->start();
    });
    connect(ls, &QProcess::errorOccurred, this, [ls, fallback](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        ls->deleteLater();
        fallback();
    });
    ls->start();
}

} // namespace skyrix
