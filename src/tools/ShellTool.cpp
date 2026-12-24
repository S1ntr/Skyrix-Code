#include "tools/ShellTool.h"

#include <QJsonArray>

#include "tools/BackgroundProcesses.h"

#include <algorithm>
#include <functional>

namespace skyrix {

QString ShellTool::shellName()
{
#ifdef Q_OS_WIN
    return QStringLiteral("PowerShell");
#else
    return QStringLiteral("bash");
#endif
}

QString ShellTool::description() const
{
    return QStringLiteral(
               "Run a command in %1 in the project root and return its combined output and exit "
               "code. Use for builds, tests, git and other CLI tools. Default timeout 120 s, at "
               "most 600 s%2. Commands are non-interactive: never start editors or prompts.")
        .arg(shellName(), m_background ? QStringLiteral("; a command that takes longer goes on in "
                                                        "the background and you are told when it "
                                                        "ends")
                                       : QString());
}

QJsonObject ShellTool::inputSchema() const
{
    QJsonObject props{
        {"command", QJsonObject{{"type", "string"}, {"description", "The command to run."}}},
        {"timeout_ms",
         QJsonObject{{"type", "integer"}, {"description", "Timeout in milliseconds."}}}};
    if (m_background)
        props.insert("background",
                     QJsonObject{{"type", "boolean"},
                                 {"description", "Keep it running in the background (dev servers, "
                                                 "watchers): returns an id at once."}});
    return {{"type", "object"}, {"properties", props}, {"required", QJsonArray{"command"}}};
}

QString ShellTool::title(const QJsonObject &input) const
{
    return input.value("command").toString().simplified();
}

QString ShellTool::preview(const QJsonObject &input, const ToolContext &ctx) const
{
    Q_UNUSED(ctx);
    return input.value("command").toString();
}

QString ShellTool::truncateOutput(const QString &text, int maxChars)
{
    if (text.size() <= maxChars)
        return text;
    const int keep = maxChars / 2;
    return text.left(keep) +
           QObject::tr("\n… [%1 characters omitted] …\n").arg(text.size() - 2 * keep) +
           text.right(keep);
}

void ShellTool::startShell(QProcess &proc, ProcessTree &tree, const QString &command)
{
    runBehindApp(proc);
#ifdef Q_OS_WIN
    tree.attach(proc); // a timeout or Stop ends everything the command started
    // UTF-8 output regardless of the console code page. -EncodedCommand (base64 of
    // UTF-16LE) avoids every quoting problem of passing the script as an argument.
    const QString script = QStringLiteral("[Console]::OutputEncoding=[System.Text.Encoding]::UTF8; "
                                          "$OutputEncoding=[System.Text.Encoding]::UTF8; ") +
                           command;
    const QByteArray utf16le(reinterpret_cast<const char *>(script.utf16()),
                             script.size() * qsizetype(sizeof(char16_t)));
    proc.start(QStringLiteral("powershell.exe"),
               {QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
                QStringLiteral("-NonInteractive"), QStringLiteral("-EncodedCommand"),
                QString::fromLatin1(utf16le.toBase64())});
#else
    Q_UNUSED(tree);
    proc.start(QStringLiteral("/bin/bash"), {QStringLiteral("-c"), command});
#endif
}

namespace {

// Computes its result after a delay (shell_output waiting for more output).
class LaterJob : public ToolJob {
public:
    LaterJob(int delayMs, std::function<ToolResult()> result, QObject *parent)
        : ToolJob(parent), m_result(std::move(result))
    {
        QTimer::singleShot(delayMs, this, [this] {
            if (!m_cancelled)
                emit finished(m_result());
        });
    }
    void cancel() override { m_cancelled = true; }

private:
    std::function<ToolResult()> m_result;
    bool m_cancelled = false;
};

} // namespace

QString ShellOutputTool::description() const
{
    return QStringLiteral(
        "Read what a background command (started with shell and background: true) printed "
        "since the last read, and whether it still runs. wait_ms (at most 30000) waits first, "
        "e.g. for a server to start.");
}

QJsonObject ShellOutputTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties",
             QJsonObject{{"id", QJsonObject{{"type", "string"},
                                            {"description", "The id shell returned, e.g. bg1."}}},
                         {"wait_ms", QJsonObject{{"type", "integer"},
                                                 {"description", "Wait before reading (ms)."}}}}},
            {"required", QJsonArray{"id"}}};
}

QString ShellOutputTool::title(const QJsonObject &input) const
{
    return input.value("id").toString();
}

ToolJob *ShellOutputTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    const QString id = input.value("id").toString();
    const int wait = std::clamp(input.value("wait_ms").toInt(0), 0, 30000);
    IBackgroundProcesses *bg = m_background;
    const QString session = ctx.sessionId;
    return new LaterJob(
        wait,
        [bg, id, session] {
            if (const auto out = bg->read(id, session))
                return ToolResult{*out, false, id};
            return ToolResult{QObject::tr("No background command %1 in this session.").arg(id),
                              true, QObject::tr("unknown id")};
        },
        parent);
}

QString ShellKillTool::description() const
{
    return QStringLiteral("Stop a background command started with shell (and everything it "
                          "started), e.g. a dev server that is no longer needed.");
}

QJsonObject ShellKillTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties",
             QJsonObject{{"id", QJsonObject{{"type", "string"},
                                            {"description", "The id shell returned, e.g. bg1."}}}}},
            {"required", QJsonArray{"id"}}};
}

QString ShellKillTool::title(const QJsonObject &input) const
{
    return input.value("id").toString();
}

ToolJob *ShellKillTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    const QString id = input.value("id").toString();
    if (!m_background->kill(id, ctx.sessionId))
        return new ImmediateJob({QObject::tr("No background command %1 in this session.").arg(id),
                                 true, QObject::tr("unknown id")},
                                parent);
    return new ImmediateJob({QObject::tr("Stopped %1.").arg(id), false, QObject::tr("stopped")},
                            parent);
}

ToolJob *ShellTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    if (m_background && input.value("background").toBool()) {
        QString error;
        const QString id = m_background->start(input.value("command").toString(), ctx.projectRoot,
                                               ctx.sessionId, &error);
        if (id.isEmpty())
            return new ImmediateJob({error, true, QObject::tr("not started")}, parent);
        return new ImmediateJob(
            {QObject::tr("Started in the background as %1. Read its output with shell_output "
                         "(id %1), stop it with shell_kill.")
                 .arg(id),
             false, QObject::tr("background %1").arg(id)},
            parent);
    }
    const int timeout = std::clamp(input.value("timeout_ms").toInt(120000), 1000, 600000);
    return new ShellJob(input.value("command").toString(), ctx.projectRoot, timeout, parent,
                        m_background, ctx.sessionId);
}

ShellJob::ShellJob(const QString &command, const QString &cwd, int timeoutMs, QObject *parent,
                   IBackgroundProcesses *background, const QString &sessionId)
    : ToolJob(parent), m_background(background), m_command(command), m_sessionId(sessionId)
{
    m_proc->setWorkingDirectory(cwd);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_proc.get(), &QProcess::readyRead, this, [this] {
        const QByteArray chunk = m_proc->readAll();
        m_output += chunk;
        emit output(chunk); // the row shows it live
    });
    connect(m_proc.get(), &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_output += m_proc->readAll();
        QString out = ShellTool::truncateOutput(QString::fromUtf8(m_output).trimmed());
        if (m_timedOut) {
            finish(
                {out + QObject::tr("\n[timed out, process killed]"), true, QObject::tr("timeout")});
            return;
        }
        if (status == QProcess::CrashExit) {
            finish({out + QObject::tr("\n[process crashed]"), true, QObject::tr("crashed")});
            return;
        }
        if (out.isEmpty())
            out = QObject::tr("(no output)");
        finish({out + QStringLiteral("\n[exit code %1]").arg(code), code != 0,
                QStringLiteral("exit %1").arg(code)});
    });
    connect(m_proc.get(), &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish({QObject::tr("Could not start %1: %2")
                        .arg(ShellTool::shellName(), m_proc->errorString()),
                    true, QObject::tr("error")});
    });
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(timeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        if (handOver(QObject::tr("It takes longer than the time limit")))
            return;
        m_timedOut = true;
        killTree();
    });

    ShellTool::startShell(*m_proc, *m_tree, command);
    m_proc->closeWriteChannel(); // no stdin: commands must not wait for input
    m_timeout.start();
}

void ShellJob::killTree() { m_tree->kill(); }

bool ShellJob::moveToBackground()
{
    return handOver(QObject::tr("The user wrote to you meanwhile"));
}

bool ShellJob::handOver(const QString &why)
{
    if (m_done || !m_background || m_proc->state() == QProcess::NotRunning)
        return false;
    m_proc->disconnect(this);
    m_output += m_proc->readAll();
    const QString out = ShellTool::truncateOutput(QString::fromUtf8(m_output).trimmed());
    const QString id =
        m_background->adopt(std::move(m_proc), std::move(m_tree), m_command, m_sessionId, m_output);
    // Said on the next turn of the event loop: the caller may still be setting the job up.
    m_done = true;
    m_timeout.stop();
    const ToolResult r{(out.isEmpty() ? QString() : out + QLatin1Char('\n')) +
                           QObject::tr("[%1: the command runs on in the background as %2. You are "
                                       "told when it ends; do not start it again. shell_output "
                                       "reads its output, shell_kill stops it.]")
                               .arg(why, id),
                       false, QObject::tr("background %1").arg(id)};
    QTimer::singleShot(0, this, [this, r] { emit finished(r); });
    return true;
}

ShellJob::~ShellJob()
{
    if (m_proc && m_proc->state() != QProcess::NotRunning) {
        m_proc->disconnect(this);
        killTree();
        m_proc->waitForFinished(2000);
    }
}

void ShellJob::cancel()
{
    if (m_done)
        return;
    m_done = true; // no finished() after an explicit cancel
    m_timeout.stop();
    m_proc->disconnect(this);
    killTree();
    m_proc->waitForFinished(2000);
}

void ShellJob::finish(ToolResult r)
{
    if (m_done)
        return;
    m_done = true;
    m_timeout.stop();
    emit finished(r);
}

} // namespace skyrix
