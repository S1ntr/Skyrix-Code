#include "tools/BackgroundProcesses.h"

#include <QProcess>

#include "platform/ProcessTree.h"
#include "tools/ShellTool.h"

#include <algorithm>

namespace skyrix {

BackgroundProcesses::BackgroundProcesses(QObject *parent) : QObject(parent) {}

BackgroundProcesses::~BackgroundProcesses()
{
    for (auto &[id, p] : m_procs)
        stop(p);
}

void BackgroundProcesses::stop(Proc &p)
{
    if (!p.process || p.process->state() == QProcess::NotRunning)
        return;
    p.process->disconnect(this);
    p.tree->kill();
    p.process->waitForFinished(2000);
    p.info.running = false;
    p.info.stopped = true;
}

QString BackgroundProcesses::start(const QString &command, const QString &cwd,
                                   const QString &sessionId, QString *error)
{
    const QList<Info> mine = list(sessionId);
    if (std::count_if(mine.cbegin(), mine.cend(), [](const Info &i) { return i.running; }) >=
        kMaxPerSession) {
        if (error)
            *error = tr("%1 background commands are running already; stop one first (shell_kill).")
                         .arg(kMaxPerSession);
        return {};
    }
    const QString id = QStringLiteral("bg%1").arg(m_next++);
    Proc &p = m_procs[id];
    p.info = {id, sessionId, command, true, false, 0, QDateTime::currentDateTime()};
    p.process = std::make_unique<QProcess>();
    p.tree = std::make_unique<ProcessTree>();
    QProcess *proc = p.process.get();
    proc->setWorkingDirectory(cwd);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(proc, &QProcess::readyRead, this, [this, id] {
        Proc &q = m_procs.at(id);
        q.output += q.process->readAll();
        if (const qsizetype over = q.output.size() - kMaxBuffer; over > 0) {
            q.output.remove(0, over);
            q.dropped += std::max<qsizetype>(0, over - q.readFrom); // unread bytes lost
            q.readFrom = std::max<qsizetype>(0, q.readFrom - over);
        }
    });
    connect(proc, &QProcess::finished, this, [this, id](int code, QProcess::ExitStatus status) {
        Proc &q = m_procs.at(id);
        q.output += q.process->readAll();
        q.info.running = false;
        q.info.exitCode = status == QProcess::CrashExit ? -1 : code;
        emit changed();
    });
    connect(proc, &QProcess::errorOccurred, this, [this, id](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        Proc &q = m_procs.at(id);
        q.output += tr("Could not start %1: %2")
                        .arg(ShellTool::shellName(), q.process->errorString())
                        .toUtf8();
        q.info.running = false;
        q.info.exitCode = -1;
        emit changed();
    });
    ShellTool::startShell(*proc, *p.tree, command);
    proc->closeWriteChannel();
    emit changed();
    return id;
}

std::optional<QString> BackgroundProcesses::read(const QString &id, const QString &sessionId)
{
    const auto it = m_procs.find(id);
    if (it == m_procs.end() || it->second.info.sessionId != sessionId)
        return std::nullopt;
    Proc &p = it->second;
    if (p.process && p.process->state() != QProcess::NotRunning)
        p.output += p.process->readAll();
    QString out = ShellTool::truncateOutput(QString::fromUtf8(p.output.mid(p.readFrom)).trimmed());
    if (p.dropped > 0)
        out = tr("[%1 bytes of older output dropped]\n").arg(p.dropped) + out;
    p.readFrom = p.output.size();
    p.dropped = 0;
    if (out.isEmpty())
        out = tr("(no new output)");
    const QString status = p.info.running   ? tr("[still running]")
                           : p.info.stopped ? tr("[stopped]")
                                            : tr("[exited with code %1]").arg(p.info.exitCode);
    return out + QLatin1Char('\n') + status;
}

bool BackgroundProcesses::kill(const QString &id, const QString &sessionId)
{
    const auto it = m_procs.find(id);
    if (it == m_procs.end() || it->second.info.sessionId != sessionId)
        return false;
    const bool was = it->second.info.running;
    stop(it->second);
    if (was)
        emit changed();
    return true;
}

void BackgroundProcesses::killSession(const QString &sessionId)
{
    bool any = false;
    for (auto it = m_procs.begin(); it != m_procs.end();) {
        if (it->second.info.sessionId == sessionId) {
            any = any || it->second.info.running;
            stop(it->second);
            it = m_procs.erase(it);
        } else {
            ++it;
        }
    }
    if (any)
        emit changed();
}

QList<IBackgroundProcesses::Info> BackgroundProcesses::list(const QString &sessionId) const
{
    QList<Info> out;
    for (const auto &[id, p] : m_procs)
        if (sessionId.isEmpty() || p.info.sessionId == sessionId)
            out.append(p.info);
    // In the order they started (ids sort as text: bg10 before bg2).
    std::stable_sort(out.begin(), out.end(), [](const Info &a, const Info &b) {
        return a.id.mid(2).toInt() < b.id.mid(2).toInt();
    });
    return out;
}

} // namespace skyrix
