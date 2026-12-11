// SessionManager: what the information panel shows about the current project: its
// folder, git branch and changes (with lines added and removed) and the memory files the
// agent reads. Git runs off the UI thread's way (its own processes, asynchronously).

#include "app/SessionManager.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>

#include "core/GitInfo.h"
#include "core/ProjectMemory.h"
#include "tools/GitTools.h"

namespace skyrix {

namespace {

constexpr int kCountedNewFiles = 40;

int countLines(const QString &path);

// Lines of a new (untracked) file, read only when it is small and again only when it changed
// (the panel asks every few seconds).
int lineCount(const QString &path)
{
    struct Known {
        qint64 size = -1;
        QDateTime at;
        int lines = -1;
    };
    static QHash<QString, Known> known;
    const QFileInfo info(path);
    const auto it = known.constFind(path);
    if (it != known.cend() && it->size == info.size() && it->at == info.lastModified())
        return it->lines;
    if (known.size() > 500)
        known.clear();
    const int n = countLines(path);
    known.insert(path, {info.size(), info.lastModified(), n});
    return n;
}

int countLines(const QString &path)
{
    QFile f(path);
    if (f.size() > 512 * 1024 || !f.open(QIODevice::ReadOnly))
        return -1;
    const QByteArray data = f.readAll();
    if (data.contains('\0'))
        return -1; // binary
    return int(data.count('\n')) + (data.isEmpty() || data.endsWith('\n') ? 0 : 1);
}

} // namespace

void SessionManager::refreshProjectInfo()
{
    if (!m_demoInfo.isEmpty()) {
        if (m_projectInfo != m_demoInfo) {
            m_projectInfo = m_demoInfo;
            emit projectInfoChanged();
        }
        return;
    }
    const QString root = currentProjectPath();
    if (root.isEmpty()) {
        if (!m_projectInfo.isEmpty()) {
            m_projectInfo = {};
            emit projectInfoChanged();
        }
        return;
    }
    const QString native = QDir::toNativeSeparators(root);
    // What needs no process: the folder and the memory files.
    // The same project keeps its git fields until git answers again (no flicker).
    QVariantMap info =
        m_projectInfo.value("path").toString() == native ? m_projectInfo : QVariantMap();
    info.insert("path", native);
    info.insert("name", QFileInfo(root).fileName());
    QVariantList memory;
    for (const MemoryFile &m : loadProjectMemory(root))
        memory.append(QVariantMap{{"name", m.name},
                                  {"path", QDir(root).filePath(m.name)},
                                  {"bytes", m.content.toUtf8().size()},
                                  {"cut", m.cut}});
    info.insert("memory", memory);
    if (info != m_projectInfo) { // views rebuild their rows on every change
        m_projectInfo = info;
        emit projectInfoChanged();
    }

    // The hook files may have changed too: announced only when they did.
    if (const QString key = QString::fromUtf8(QJsonDocument::fromVariant(hooks()).toJson());
        key != m_hooksKey) {
        m_hooksKey = key;
        emit hooksChanged();
    }
    if (m_gitProbe) // one at a time; the latest answer wins
        return;
    ToolJob *job = startGitJob(
        {{QStringLiteral("git"),
          {"-c", "core.quotepath=false", "status", "--porcelain=v1", "-b", "-z"}},
         {QStringLiteral("git"),
          {"-c", "core.quotepath=false", "diff", "--numstat", "-z", "HEAD"}}},
        {root, {}},
        [this, root](const GitOutput &o) -> ToolResult {
            QVariantMap info = m_projectInfo;
            if (info.value("path").toString() != QDir::toNativeSeparators(root))
                return {}; // the project changed meanwhile
            GitSummary s;
            if (!o.failedToStart && o.codes.value(0, 1) == 0) {
                s = parseGitStatus(o.out.value(0));
                if (o.codes.value(1, 1) == 0)
                    applyNumstat(s, o.out.value(1));
            }
            QVariantList files;
            int added = 0, removed = 0;
            int counted = 0; // new files are read to count their lines: a few, small ones
            for (GitFileChange &f : s.files) {
                if (f.status == QLatin1String("?") && f.added < 0 && !f.path.endsWith('/') &&
                    counted++ < kCountedNewFiles)
                    if (const int n = lineCount(QDir(root).filePath(f.path)); n >= 0) {
                        f.added = n;
                        f.removed = 0;
                    }
                added += std::max(0, f.added);
                removed += std::max(0, f.removed);
                files.append(QVariantMap{{"path", f.path},
                                         {"status", f.status},
                                         {"added", f.added},
                                         {"removed", f.removed},
                                         {"staged", f.staged}});
            }
            info.insert("isRepo", s.isRepo);
            info.insert("branch", s.branch);
            info.insert("upstream", s.upstream);
            info.insert("ahead", s.ahead);
            info.insert("behind", s.behind);
            info.insert("files", files);
            info.insert("added", added);
            info.insert("removed", removed);
            if (info != m_projectInfo) {
                m_projectInfo = info;
                emit projectInfoChanged();
            }
            return {};
        },
        this);
    m_gitProbe = job;
    connect(job, &ToolJob::finished, this, [this, job] {
        job->deleteLater();
        m_gitProbe.clear();
    });
}

} // namespace skyrix
