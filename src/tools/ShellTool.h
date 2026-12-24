#pragma once

#include <QElapsedTimer>
#include <QProcess>
#include <QTimer>

#include <memory>

#include "platform/ProcessTree.h"
#include "tools/Tool.h"

namespace skyrix {

// Runs a command in the OS shell (PowerShell on Windows, bash elsewhere) in the
// project root, with a timeout. stdout and stderr are merged; long output keeps
// its head and tail.
class IBackgroundProcesses;

class ShellTool : public ITool {
public:
    // With `background`, a call may start a command that keeps running (background: true).
    explicit ShellTool(IBackgroundProcesses *background = nullptr) : m_background(background) {}
    QString name() const override { return QStringLiteral("shell"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Execute; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("terminal"); }
    QString preview(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    static QString shellName();
    // Starts `command` in the OS shell (UTF-8 output, attached to `tree`).
    static void startShell(QProcess &proc, ProcessTree &tree, const QString &command);
    // Keeps the first and last part of very long output.
    static QString truncateOutput(const QString &text, int maxChars = 30000);

private:
    IBackgroundProcesses *m_background;
};

// Reads what a background command printed since the last read (optionally waiting).
class ShellOutputTool : public ITool {
public:
    explicit ShellOutputTool(IBackgroundProcesses *background) : m_background(background) {}
    QString name() const override { return QStringLiteral("shell_output"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("terminal"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

private:
    IBackgroundProcesses *m_background;
};

// Stops a background command (and everything it started).
class ShellKillTool : public ITool {
public:
    explicit ShellKillTool(IBackgroundProcesses *background) : m_background(background) {}
    QString name() const override { return QStringLiteral("shell_kill"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Execute; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("terminal"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

private:
    IBackgroundProcesses *m_background;
};

class ShellJob : public ToolJob {
    Q_OBJECT
public:
    // With `background`, a command that runs longer than `timeoutMs` goes on there instead of
    // being ended.
    ShellJob(const QString &command, const QString &cwd, int timeoutMs, QObject *parent,
             IBackgroundProcesses *background = nullptr, const QString &sessionId = {});
    ~ShellJob() override;
    void cancel() override;
    bool moveToBackground() override;

private:
    void finish(ToolResult r);
    // Ends the shell and everything it started (Windows job object / Unix process group).
    void killTree();
    bool handOver(const QString &why);
    std::unique_ptr<QProcess> m_proc = std::make_unique<QProcess>();
    std::unique_ptr<ProcessTree> m_tree = std::make_unique<ProcessTree>();
    IBackgroundProcesses *m_background;
    QString m_command;
    QString m_sessionId;
    QTimer m_timeout;
    QByteArray m_output;
    bool m_done = false;
    bool m_timedOut = false;
};

} // namespace skyrix
