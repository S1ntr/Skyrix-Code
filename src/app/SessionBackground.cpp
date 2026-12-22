// SessionManager: what the agent runs in the background (its own background commands and
// the commands and agents Claude Code leaves running) for the Info panel: the list, a
// stop, and the live output of the one the user watches.

#include <QFile>
#include <QRegularExpression>

#include "app/SessionManager.h"
#include "providers/IProvider.h"

#include <algorithm>

namespace skyrix {

namespace {

constexpr auto kCliPrefix = QLatin1String("cli:");
// How much of a long output file is shown when the user starts watching it.
constexpr qint64 kFirstRead = qint64(256) * 1024;

// A command as one line of the list: what it does, without the `cd <folder>` agents start
// theirs with. A script of several lines is run on (the row cuts it at its edge).
QString commandLine(const QString &command)
{
    static const QRegularExpression cd(
        QStringLiteral(R"re(^\s*cd\s+(?:"[^"]*"|'[^']*'|\S+?)\s*(?:&&|;|\n)\s*)re"));
    QString c = command;
    for (QRegularExpressionMatch m = cd.match(c); m.hasMatch(); m = cd.match(c))
        c.remove(0, m.capturedLength());
    c = c.simplified();
    if (c.isEmpty())
        c = command.simplified();
    return c.left(300);
}

// What the agent said the command is for; "" when that is only the command again.
QString purpose(const QString &description, const QString &command)
{
    QString d = description.simplified();
    const QString c = command.simplified();
    QString start = d;
    while (start.endsWith(QChar(0x2026)) || start.endsWith(QLatin1Char('.')))
        start.chop(1); // the CLI cuts a long one
    return c.startsWith(start) ? QString() : d.left(300);
}

} // namespace

QVariantList SessionManager::backgroundCommands() const
{
    QVariantList out;
    if (m_currentSession.isEmpty())
        return out;
    struct Row {
        QDateTime startedAt;
        QVariantMap map;
    };
    QList<Row> rows;
    const auto ms = [](const QDateTime &t) { return t.isValid() ? t.toMSecsSinceEpoch() : 0; };
    for (const auto &i : m_background.list(m_currentSession)) {
        const QString status = i.running   ? QString()
                               : i.stopped ? tr("stopped")
                                           : tr("exit %1").arg(i.exitCode);
        rows.append({i.startedAt,
                     {{"id", i.id},
                      {"command", commandLine(i.command)},
                      {"full", i.command},
                      {"detail", QString()},
                      {"running", i.running},
                      {"stopped", i.stopped},
                      {"failed", !i.running && !i.stopped && i.exitCode != 0},
                      {"exitCode", i.exitCode},
                      {"status", status},
                      {"startedAt", ms(i.startedAt)},
                      {"endedAt", ms(i.endedAt)},
                      {"canStop", i.running},
                      {"hasOutput", true}}});
    }
    const auto run = m_runs.constFind(m_currentSession);
    const bool canStop = run != m_runs.cend() && run->stream;
    for (const CliTask &t : m_cliTasks.value(m_currentSession)) {
        QString status;
        if (!t.running) {
            static const QRegularExpression exitCode(QStringLiteral("exit code (\\d+)"));
            const QRegularExpressionMatch m = exitCode.match(t.summary);
            status = t.stopped      ? tr("stopped")
                     : t.lost       ? tr("ended")
                     : m.hasMatch() ? tr("exit %1").arg(m.captured(1))
                     : t.failed     ? tr("failed")
                                    : tr("done");
        }
        // Never a row without a name.
        const QString what = !t.command.isEmpty()       ? t.command
                             : !t.description.isEmpty() ? t.description
                                                        : tr("Background task");
        rows.append(
            {t.startedAt,
             {{"id", QString(kCliPrefix + t.taskId)},
              {"command", commandLine(what)},
              {"detail", t.command.isEmpty() ? QString() : purpose(t.description, t.command)},
              {"full", what},
              {"running", t.running},
              {"stopped", t.stopped},
              {"failed", t.failed && !t.stopped},
              {"exitCode", t.failed ? 1 : 0},
              {"status", status},
              {"startedAt", ms(t.startedAt)},
              {"endedAt", ms(t.endedAt)},
              {"canStop", t.running && canStop},
              {"hasOutput", !t.outputPath.isEmpty()}}});
    }
    // What runs first, then newest first.
    std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        const bool ra = a.map.value("running").toBool(), rb = b.map.value("running").toBool();
        return ra != rb ? ra : a.startedAt > b.startedAt;
    });
    for (const Row &r : rows)
        out.append(r.map);
    return out;
}

void SessionManager::stopBackground(const QString &id)
{
    if (!id.startsWith(kCliPrefix)) {
        m_background.kill(id, m_currentSession);
        return;
    }
    const QString taskId = id.mid(kCliPrefix.size());
    const auto run = m_runs.constFind(m_currentSession);
    if (run == m_runs.cend() || !run->stream || !run->stream->stopTask(taskId))
        return;
    for (CliTask &t : m_cliTasks[m_currentSession])
        if (t.taskId == taskId)
            t.stopAsked = true; // it reports how it ended; "stopped", not "failed"
}

void SessionManager::noteCliTask(const QString &sessionId, const AgentEvent &e)
{
    using T = AgentEvent::Type;
    if (e.taskId.isEmpty())
        return;
    QList<CliTask> &tasks = m_cliTasks[sessionId];
    auto it = std::find_if(tasks.begin(), tasks.end(),
                           [&](const CliTask &t) { return t.taskId == e.taskId; });
    if (it == tasks.end()) {
        if (e.type == T::TaskFinished)
            return; // never seen start (an earlier run of the app)
        CliTask t;
        t.taskId = e.taskId;
        t.startedAt = QDateTime::currentDateTime();
        tasks.append(t);
        it = std::prev(tasks.end());
    }
    if (it->toolId.isEmpty())
        it->toolId = e.toolId;
    if (e.type == T::TaskSpawned && !e.text.isEmpty())
        it->description = e.text;
    // The call that started it: a shell command, or an agent's task. Looked up whatever the
    // first news is: a command that ran into its time limit goes on in the background without
    // being announced, only its output file is told.
    if (it->command.isEmpty() && !it->toolId.isEmpty()) {
        if (const auto run = m_runs.constFind(sessionId); run != m_runs.cend()) {
            const QJsonObject input = run->cliToolCalls.value(it->toolId).value("input").toObject();
            it->command = input.value("command").toString().trimmed();
            if (it->description.isEmpty())
                it->description = input.value("description").toString().trimmed();
        }
    }
    if (e.type == T::TaskOutputFile) {
        it->outputPath = e.path;
    } else if (e.type == T::TaskFinished) {
        it->running = false;
        it->failed = e.isError;
        it->stopped = e.isError && it->stopAsked;
        it->summary = e.text;
        it->endedAt = QDateTime::currentDateTime();
    }
    if (sessionId == m_currentSession) {
        emit backgroundChanged();
        if (m_watchedBg == kCliPrefix + e.taskId)
            pollBackgroundOutput();
    }
}

void SessionManager::endCliTasks(const QString &sessionId, bool stopped)
{
    const auto tasks = m_cliTasks.find(sessionId);
    if (tasks == m_cliTasks.end())
        return;
    bool any = false;
    for (CliTask &t : *tasks) {
        if (!t.running)
            continue;
        t.running = false;
        t.stopped = stopped || t.stopAsked;
        t.lost = !t.stopped;
        t.endedAt = QDateTime::currentDateTime();
        any = true;
    }
    if (any && sessionId == m_currentSession)
        emit backgroundChanged();
}

void SessionManager::setWatchedBackground(const QString &id)
{
    if (id == m_watchedBg)
        return;
    m_watchedBg = id;
    m_bgOutput = CommandOutput(20000);
    m_bgOffset = 0;
    m_bgText.clear();
    emit watchedBackgroundChanged();
    emit backgroundOutputChanged();
    if (id.isEmpty()) {
        m_bgPoll.stop();
        return;
    }
    pollBackgroundOutput();
    m_bgPoll.start();
}

void SessionManager::pollBackgroundOutput()
{
    if (m_watchedBg.isEmpty() || m_currentSession.isEmpty()) {
        m_bgPoll.stop();
        return;
    }
    bool running = false;
    QByteArray chunk;
    if (!m_watchedBg.startsWith(kCliPrefix)) {
        for (const auto &i : m_background.list(m_currentSession))
            if (i.id == m_watchedBg)
                running = i.running;
        chunk = m_background.tail(m_watchedBg, m_currentSession, &m_bgOffset);
    } else {
        const QString taskId = m_watchedBg.mid(kCliPrefix.size());
        QString path;
        for (const CliTask &t : m_cliTasks.value(m_currentSession)) {
            if (t.taskId == taskId) {
                path = t.outputPath;
                running = t.running;
            }
        }
        QFile f(path);
        if (!path.isEmpty() && f.open(QIODevice::ReadOnly)) {
            const qint64 size = f.size();
            if (m_bgOffset == 0 && size > kFirstRead) {
                m_bgOffset = size - kFirstRead; // a long log: its end
                m_bgOutput.feed(QStringLiteral("…\n"));
            }
            if (size < m_bgOffset)
                m_bgOffset = 0; // rewritten from the start
            if (size > m_bgOffset && f.seek(m_bgOffset)) {
                chunk = f.read(std::min<qint64>(size - m_bgOffset, 4 * kFirstRead));
                m_bgOffset += chunk.size();
            }
        }
    }
    if (!chunk.isEmpty()) {
        m_bgOutput.feed(chunk);
        const QString text = m_bgOutput.text();
        if (text != m_bgText) {
            m_bgText = text;
            emit backgroundOutputChanged();
        }
    }
    // Ended and read to the end: nothing more comes.
    if (!running && chunk.isEmpty())
        m_bgPoll.stop();
    else if (!m_bgPoll.isActive())
        m_bgPoll.start();
}

} // namespace skyrix
