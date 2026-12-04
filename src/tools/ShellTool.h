#pragma once

#include <QElapsedTimer>
#include <QProcess>
#include <QTimer>

#include "tools/Tool.h"

namespace skyrix {

// Runs a command in the OS shell (PowerShell on Windows, bash elsewhere) in the
// project root, with a timeout. stdout and stderr are merged; long output keeps
// its head and tail.
class ShellTool : public ITool {
public:
    QString name() const override { return QStringLiteral("shell"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Execute; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("terminal"); }
    QString preview(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    static QString shellName();
    // Keeps the first and last part of very long output.
    static QString truncateOutput(const QString &text, int maxChars = 30000);
};

class ShellJob : public ToolJob {
    Q_OBJECT
public:
    ShellJob(const QString &command, const QString &cwd, int timeoutMs, QObject *parent);
    ~ShellJob() override;
    void cancel() override;

private:
    void finish(ToolResult r);
    // Ends the shell and everything it started (Windows job object / Unix process group).
    void killTree();
#ifdef Q_OS_WIN
    void *m_job = nullptr; // HANDLE
#endif

    QProcess m_proc;
    QTimer m_timeout;
    QByteArray m_output;
    bool m_done = false;
    bool m_timedOut = false;
};

} // namespace skyrix
