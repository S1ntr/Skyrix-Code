#pragma once

#include <QAbstractItemModel>
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

#include "agent/AgentEvent.h"
#include "app/TranscriptModel.h"
#include "core/SessionStore.h"

namespace skyrix {

class ProviderRegistry;
class ProviderStream;
class StatsController;

// Projects → sessions, the open session's transcript and the native agent loop.
// Exposed to QML as the `Sessions` singleton; `projects` has the shape the shell
// is built against: {id, name, path, branch, expanded, sessions[{id, title, agent, time,
// running}]}.
class SessionManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList projects READ projects NOTIFY projectsChanged)
    Q_PROPERTY(QString currentProjectId READ currentProjectId NOTIFY currentChanged)
    Q_PROPERTY(QString currentSessionId READ currentSessionId NOTIFY currentChanged)
    Q_PROPERTY(QAbstractItemModel *transcript READ transcript NOTIFY currentChanged)
    // State of the current session's agent turn.
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString status READ status NOTIFY runningChanged)
    // The history ends with an unanswered user turn and nothing runs.
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY runningChanged)
    // Messages written while the agent works: [{id, text}], oldest first. They are
    // sent one by one as turns finish; a stopped or failed turn pauses the queue.
    Q_PROPERTY(QVariantList queue READ queue NOTIFY queueChanged)
    // Run settings of the current session (a new session takes the last used ones).
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY runSettingsChanged)
    Q_PROPERTY(QString effort READ effort WRITE setEffort NOTIFY runSettingsChanged)
    Q_PROPERTY(QString permission READ permission WRITE setPermission NOTIFY runSettingsChanged)

public:
    SessionManager(QString dbConnection, ProviderRegistry *registry, StatsController *stats,
                   QObject *parent = nullptr);
    ~SessionManager() override;

    QVariantList projects() const { return m_projects; }
    QString currentProjectId() const { return m_currentProject; }
    QString currentSessionId() const { return m_currentSession; }
    QAbstractItemModel *transcript();
    bool running() const;
    QString status() const;
    bool canRetry() const;
    QVariantList queue() const;

    QString model() const { return m_model; }
    QString effort() const { return m_effort; }
    QString permission() const { return m_permission; }
    void setModel(const QString &model);
    void setEffort(const QString &effort);
    void setPermission(const QString &permission);

    // Accepts a local path or a file:// URL. Returns the project id ("" on failure).
    Q_INVOKABLE QString addProject(const QString &pathOrUrl);
    Q_INVOKABLE void removeProject(const QString &id);
    Q_INVOKABLE void setExpanded(const QString &id, bool expanded);
    Q_INVOKABLE void newSession(const QString &projectId);
    Q_INVOKABLE void openSession(const QString &id);
    Q_INVOKABLE void deleteSession(const QString &id);
    // Starts a turn in the current session (creating it from the draft). False when
    // there is no project or the session is already running.
    Q_INVOKABLE bool send(const QString &text);
    // Sends right away: interrupts a running turn first. Empty text sends the
    // oldest queued message instead.
    Q_INVOKABLE bool sendNow(const QString &text);
    Q_INVOKABLE void sendQueuedNow(const QString &id);
    Q_INVOKABLE void removeQueued(const QString &id);
    // Removes a queued message and returns its text, for editing in the composer.
    Q_INVOKABLE QString takeQueued(const QString &id);
    Q_INVOKABLE void stop();
    // Re-runs the last turn when the history ends with an unanswered user message.
    Q_INVOKABLE void retry();

    // Picks the first available model when none is chosen (providers changed).
    void ensureModel();
    // Dev only (--demo-usage): sample projects/sessions/messages for screenshots.
    void seedDemo();

    static QString relativeTime(const QDateTime &t, const QDateTime &now);
    static QString readBranch(const QString &projectPath);
    static QString titleFrom(const QString &text);
    // History to resend to `targetProvider`. Its own turns go verbatim (thinking
    // signatures stay bound to it); turns of another provider are reduced to their
    // text, since signatures and provider block types are not portable. Consecutive
    // user turns (after a stopped or failed turn, or a dropped empty turn) are
    // merged. Stored rows are never rewritten.
    static QJsonArray buildHistory(const QList<MessageRecord> &messages,
                                   const QString &targetProvider = {});
    static QList<TranscriptModel::Item> itemsFromMessages(const QList<MessageRecord> &messages);

signals:
    void projectsChanged();
    void currentChanged();
    void runningChanged();
    void queueChanged();
    void runSettingsChanged();

private:
    struct Run {
        QPointer<ProviderStream> stream;
        QHash<int, int> rows; // provider block index → transcript row
        QString model;
        QString provider;
        QString status;
        Usage usage;
        bool sawError = false;
    };

    struct Queued {
        QString id;
        QString text;
    };

    TranscriptModel *transcriptFor(const QString &sessionId);
    bool deliver(const QString &sessionId, const QString &text);
    void drainQueue(const QString &sessionId);
    void interrupt(const QString &sessionId);
    void startTurn(const QString &sessionId);
    void onEvent(const QString &sessionId, const AgentEvent &e);
    void onFinished(const QString &sessionId, bool ok, const QJsonArray &content,
                    const QString &stopReason);
    void addError(const QString &sessionId, const QString &title, const QString &text);
    void addNotice(const QString &sessionId, const QString &text);
    void touch(const QString &sessionId);
    void setCurrent(const QString &projectId, const QString &sessionId);
    void persistRunSettings();
    void rebuildProjects();
    QString systemPrompt(const ProjectRecord &p) const;
    std::optional<ProjectRecord> project(const QString &id) const;

    SessionStore m_store;
    ProviderRegistry *m_registry;
    StatsController *m_stats;
    QVariantList m_projects;
    QHash<QString, QString> m_branches; // project id → branch
    QString m_currentProject;
    QString m_currentSession;
    QString m_model;
    QString m_effort = QStringLiteral("high");
    QString m_permission = QStringLiteral("ask");
    TranscriptModel m_draft;
    QHash<QString, TranscriptModel *> m_transcripts;
    QHash<QString, Run> m_runs;
    QHash<QString, QList<Queued>> m_queues; // session id → queued messages (in memory)
    QTimer m_clock;
};

} // namespace skyrix
