#pragma once

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>

#include <map>
#include <memory>
#include <optional>

#include <QProcess>

#include "platform/ProcessTree.h"

namespace skyrix {

// What the agent runs in the background (dev servers, watchers, long builds): the
// shell tool starts a command and returns at once, shell_output reads what it printed
// since the last read, shell_kill ends it. Each process belongs to a session and ends
// with it (and with the app).
class IBackgroundProcesses {
public:
    struct Info {
        QString id;
        QString sessionId;
        QString command;
        bool running = false;
        bool stopped = false; // ended by shell_kill, the user or its session
        int exitCode = 0;
        QDateTime startedAt;
        QDateTime endedAt; // invalid while it runs
        // Began in the foreground: the agent did not ask for it and is told when it ends.
        bool moved = false;
    };
    virtual ~IBackgroundProcesses() = default;
    // Empty id + `error` when it cannot start (too many running in the session).
    virtual QString start(const QString &command, const QString &cwd, const QString &sessionId,
                          QString *error) = 0;
    // Takes over a command that runs already, with what it printed so far (the agent has seen
    // that): it runs on to its end, however many run. Returns its id.
    virtual QString adopt(std::unique_ptr<QProcess> process, std::unique_ptr<ProcessTree> tree,
                          const QString &command, const QString &sessionId,
                          const QByteArray &output) = 0;
    // Output since the last read and a status line; nullopt for an unknown id or another
    // session's process.
    virtual std::optional<QString> read(const QString &id, const QString &sessionId) = 0;
    virtual bool kill(const QString &id, const QString &sessionId) = 0;
    // What it printed from byte `*offset` on (counted from its start), for someone watching
    // it; the agent's own reads (read) are not moved. `*offset` moves to the end; output
    // dropped meanwhile is skipped. Empty for an unknown id or another session's process.
    virtual QByteArray tail(const QString &id, const QString &sessionId, qint64 *offset) = 0;
    virtual void killSession(const QString &sessionId) = 0;
    // In the order they started.
    virtual QList<Info> list(const QString &sessionId = {}) const = 0;
};

class BackgroundProcesses : public QObject, public IBackgroundProcesses {
    Q_OBJECT
public:
    static constexpr int kMaxPerSession = 8;
    static constexpr qsizetype kMaxBuffer = qsizetype(1024) * 1024; // older output is dropped

    explicit BackgroundProcesses(QObject *parent = nullptr);
    ~BackgroundProcesses() override;

    QString start(const QString &command, const QString &cwd, const QString &sessionId,
                  QString *error) override;
    QString adopt(std::unique_ptr<QProcess> process, std::unique_ptr<ProcessTree> tree,
                  const QString &command, const QString &sessionId,
                  const QByteArray &output) override;
    std::optional<QString> read(const QString &id, const QString &sessionId) override;
    bool kill(const QString &id, const QString &sessionId) override;
    QByteArray tail(const QString &id, const QString &sessionId, qint64 *offset) override;
    void killSession(const QString &sessionId) override;
    QList<Info> list(const QString &sessionId = {}) const override;

signals:
    void changed(); // started, ended or killed
    // A command taken over (adopt) ended by itself.
    void movedEnded(const QString &id, const QString &sessionId);

private:
    struct Proc {
        std::unique_ptr<QProcess> process;
        std::unique_ptr<ProcessTree> tree;
        Info info;
        QByteArray output;
        qsizetype readFrom = 0; // offset of the first unread byte in `output`
        qint64 dropped = 0;     // bytes dropped from the front since the last read
        qint64 total = 0;       // bytes it printed in all (output holds the last ones)
    };
    void append(Proc &p, const QByteArray &bytes);
    void watch(const QString &id);
    void stop(Proc &p);

    std::map<QString, Proc> m_procs; // id → process (ended ones stay readable)
    int m_next = 1;
};

} // namespace skyrix
