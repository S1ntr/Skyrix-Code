// SessionManager: what the information panel shows about the current project: its
// folder, git branch and changes (with lines added and removed) and the memory files the
// agent reads. Git runs off the UI thread's way (its own processes, asynchronously).

#include "app/SessionManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include "core/GitInfo.h"
#include "core/ProjectMemory.h"
#include "tools/GitTools.h"

namespace skyrix {

namespace {

// Lines of a new (untracked) file, read only when it is small.
int lineCount(const QString &path)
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
        m_projectInfo = {};
        emit projectInfoChanged();
        return;
    }
    // What needs no process: the folder and the memory files.
    QVariantMap info =
        m_projectInfo.value("path").toString() == root ? m_projectInfo : QVariantMap();
    info.insert("path", QDir::toNativeSeparators(root));
    info.insert("name", QFileInfo(root).fileName());
    QVariantList memory;
    for (const MemoryFile &m : loadProjectMemory(root))
        memory.append(QVariantMap{{"name", m.name},
                                  {"path", QDir(root).filePath(m.name)},
                                  {"bytes", m.content.toUtf8().size()},
                                  {"cut", m.cut}});
    info.insert("memory", memory);
    m_projectInfo = info;
    emit projectInfoChanged();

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
            for (GitFileChange &f : s.files) {
                if (f.status == QLatin1String("?") && f.added < 0 && !f.path.endsWith('/'))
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
            m_projectInfo = info;
            emit projectInfoChanged();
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
