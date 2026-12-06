#include "core/FileIndex.h"

#include <QDir>
#include <QDirIterator>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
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

} // namespace

GitFileIndex::GitFileIndex(QObject *parent) : QObject(parent)
{
    m_git = QStandardPaths::findExecutable(QStringLiteral("git"));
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
        if (!d.isEmpty() && !implied.contains(d) && !out.contains(d))
            out << d;
    }
    std::sort(out.begin(), out.end());
    return out;
}

FileScan GitFileIndex::walk(const QString &root, int limit)
{
    static const QStringList skip{".git", "node_modules", "build",  "dist",  "out", ".venv",
                                  "venv", "__pycache__",  "target", ".idea", ".vs", ".cache"};
    FileScan scan;
    scan.root = QDir::cleanPath(root);
    const QDir base(scan.root);
    QList<QString> dirs{scan.root};
    QStringList seen; // every folder walked, for the empty ones
    while (!dirs.isEmpty()) {
        const QString dir = dirs.takeFirst();
        QDirIterator it(dir, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
        while (it.hasNext()) {
            it.next();
            const QFileInfo fi = it.fileInfo();
            if (fi.isDir()) {
                if (!skip.contains(fi.fileName()) && !fi.isSymLink()) {
                    dirs << fi.filePath();
                    seen << base.relativeFilePath(fi.filePath());
                }
                continue;
            }
            scan.files << base.relativeFilePath(fi.filePath());
            if (scan.files.size() >= limit) {
                scan.truncated = true;
                dirs.clear();
                break;
            }
        }
    }
    std::sort(scan.files.begin(), scan.files.end());
    if (!scan.truncated)
        scan.dirs = emptyDirs(seen, scan.files);
    return scan;
}

void GitFileIndex::scan(const QString &root, std::function<void(const FileScan &)> done)
{
    const QString cleanRoot = QDir::cleanPath(root);
    auto fallback = [cleanRoot, done] { done(walk(cleanRoot, kWalkLimit)); };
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
        if (code != 0 || !self) {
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
