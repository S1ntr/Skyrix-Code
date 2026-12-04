#include "tools/ShellTool.h"

#include <QJsonArray>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif

#include <algorithm>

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
               "most 600 s. Commands are non-interactive: never start editors or prompts.")
        .arg(shellName());
}

QJsonObject ShellTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties",
             QJsonObject{{"command",
                          QJsonObject{{"type", "string"}, {"description", "The command to run."}}},
                         {"timeout_ms", QJsonObject{{"type", "integer"},
                                                    {"description", "Timeout in milliseconds."}}}}},
            {"required", QJsonArray{"command"}}};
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

ToolJob *ShellTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    const int timeout = std::clamp(input.value("timeout_ms").toInt(120000), 1000, 600000);
    return new ShellJob(input.value("command").toString(), ctx.projectRoot, timeout, parent);
}

ShellJob::ShellJob(const QString &command, const QString &cwd, int timeoutMs, QObject *parent)
    : ToolJob(parent)
{
    m_proc.setWorkingDirectory(cwd);
    m_proc.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_proc, &QProcess::readyRead, this, [this] { m_output += m_proc.readAll(); });
    connect(&m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_output += m_proc.readAll();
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
    connect(&m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish({QObject::tr("Could not start %1: %2")
                        .arg(ShellTool::shellName(), m_proc.errorString()),
                    true, QObject::tr("error")});
    });
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(timeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        m_timedOut = true;
        killTree();
    });

#ifdef Q_OS_WIN
    // Every process the command starts joins this job; closing it kills them all.
    m_job = CreateJobObjectW(nullptr, nullptr);
    if (m_job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &info, sizeof(info));
        connect(&m_proc, &QProcess::started, this, [this] {
            if (HANDLE h = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE,
                                       DWORD(m_proc.processId()))) {
                AssignProcessToJobObject(m_job, h);
                CloseHandle(h);
            }
        });
    }
    // UTF-8 output regardless of the console code page. -EncodedCommand (base64 of
    // UTF-16LE) avoids every quoting problem of passing the script as an argument.
    const QString script = QStringLiteral("[Console]::OutputEncoding=[System.Text.Encoding]::UTF8; "
                                          "$OutputEncoding=[System.Text.Encoding]::UTF8; ") +
                           command;
    const QByteArray utf16le(reinterpret_cast<const char *>(script.utf16()),
                             script.size() * qsizetype(sizeof(char16_t)));
    m_proc.start(QStringLiteral("powershell.exe"),
                 {QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
                  QStringLiteral("-NonInteractive"), QStringLiteral("-EncodedCommand"),
                  QString::fromLatin1(utf16le.toBase64())});
#else
    // Own process group, so a timeout or Stop also ends what the command started.
    m_proc.setChildProcessModifier([] { ::setpgid(0, 0); });
    m_proc.start(QStringLiteral("/bin/bash"), {QStringLiteral("-c"), command});
#endif
    m_proc.closeWriteChannel(); // no stdin: commands must not wait for input
    m_timeout.start();
}

void ShellJob::killTree()
{
#ifdef Q_OS_WIN
    if (m_job)
        TerminateJobObject(m_job, 1);
#else
    if (m_proc.processId() > 0)
        ::kill(-pid_t(m_proc.processId()), SIGKILL);
#endif
    m_proc.kill();
}

ShellJob::~ShellJob()
{
    if (m_proc.state() != QProcess::NotRunning) {
        m_proc.disconnect(this);
        killTree();
        m_proc.waitForFinished(2000);
    }
#ifdef Q_OS_WIN
    if (m_job)
        CloseHandle(m_job);
#endif
}

void ShellJob::cancel()
{
    if (m_done)
        return;
    m_done = true; // no finished() after an explicit cancel
    m_timeout.stop();
    m_proc.disconnect(this);
    killTree();
    m_proc.waitForFinished(2000);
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
