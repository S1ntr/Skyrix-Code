#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace skyrix {

struct ProjectRecord {
    QString id;
    QString name;
    QString path;
    QDateTime createdAt;
    bool expanded = true;
    qint64 pinnedAt = 0; // when it was pinned to the top (ms since epoch); 0 = not pinned
};

struct SessionRecord {
    QString id;
    QString projectId;
    QString title;
    QString model;
    QString provider;
    QString effort;
    QString permission;
    QDateTime createdAt;
    QDateTime updatedAt;
    QString parentId; // the session it belongs to (side chat, subagent); "" for its own
    QString kind;     // under a parent: "" = side chat, "agent" = a subagent's run
    // Sandbox: the git worktree the session works in ("" = the project folder), the commit
    // it started from (what "apply" diffs against) and its branch.
    QString worktree;
    QString sandboxBase;
    QString sandboxBranch;
    bool sandboxed() const { return !worktree.isEmpty(); }
    bool isSide() const { return !parentId.isEmpty() && kind.isEmpty(); }
    bool isAgent() const { return kind == QLatin1String("agent"); }
};

// One provider-native turn. `content` is stored exactly as sent/received
// (for Anthropic: the Messages API content block array) and never edited.
struct MessageRecord {
    qint64 id = 0;
    QString sessionId;
    int seq = 0;
    QString role; // user | assistant
    QString provider;
    QJsonArray content;
    QString stopReason;
    QDateTime createdAt;
};

// SQLite persistence for projects, sessions and their message history.
// Messages are append-only: thinking blocks are bound to the conversation and
// earlier turns are resent verbatim.
class SessionStore {
public:
    explicit SessionStore(QString connectionName);

    QList<ProjectRecord> projects() const; // in creation order
    std::optional<ProjectRecord> projectByPath(const QString &path) const;
    bool addProject(const ProjectRecord &p);
    bool removeProject(const QString &id); // cascades to sessions + messages
    bool setExpanded(const QString &id, bool expanded);
    // Pins the project to the top of the sidebar (`at` = when, ms) or unpins it (0).
    bool setPinned(const QString &id, qint64 at);

    QList<SessionRecord>
    sessions(const QString &projectId) const; // most recent first, no side chats
    // The side chat of a session (the latest one), if it has one (never a subagent).
    std::optional<SessionRecord> childSession(const QString &parentId) const;
    // The subagents' sessions of a session, in the order they started.
    QList<SessionRecord> agentSessions(const QString &parentId) const;
    std::optional<SessionRecord> session(const QString &id) const;
    bool addSession(const SessionRecord &s);
    bool updateSession(const SessionRecord &s); // title, run settings, updated_at
    bool removeSession(const QString &id);      // with its side chats
    // Sessions with a message containing `text` (case-insensitive for ASCII).
    QStringList sessionsContaining(const QString &text) const;

    QList<MessageRecord> messages(const QString &sessionId) const;
    // The user's messages after the agent's last one, without reading the rest (the agent's
    // turns can be megabytes). skipPartial: an answer cut off at the very end (interrupted or
    // failed) does not count as one.
    QList<MessageRecord> messagesSinceAnswer(const QString &sessionId,
                                             bool skipPartial = false) const; // seq order
    // Assigns id and the next seq of the session.
    bool appendMessage(MessageRecord &m);
    // The turn being written, kept block by block (`pos` orders them; the same one again
    // replaces it) until finishTurn() stores the whole message, or clearTurn() drops it.
    bool keepBlock(const QString &sessionId, int pos, const QString &role, const QString &provider,
                   const QJsonObject &block);
    bool finishTurn(MessageRecord &m); // appendMessage + clearTurn in one step
    bool clearTurn(const QString &sessionId);
    // Turns that never ended (the app crashed or was closed meanwhile) become messages, the
    // agent's with the stop reason "closed". Only while no other instance writes turns.
    int recoverTurns();
    // Rewind: drops the messages with seq >= fromSeq (the conversation goes back to
    // before that user message). The only operation that removes stored turns.
    bool truncateFrom(const QString &sessionId, int fromSeq);

    // Prompt + output tokens of the session's latest model call (usage table), -1 if none.
    qint64 lastContextTokens(const QString &sessionId) const;

    QString setting(const QString &key, const QString &fallback = {}) const;
    bool setSetting(const QString &key, const QString &value);

private:
    QString m_conn;
};

} // namespace skyrix
