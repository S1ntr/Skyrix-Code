#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace skyrix {

// File snapshots for undo and rewind. Before an agent tool edits a file, the file's
// current content (or its absence) is stored once per user turn. Turns are named
// by the seq of the user message that started them. Changes made by shell
// commands are not captured.
class CheckpointStore {
public:
    struct Snapshot {
        QString path; // absolute
        bool existed = false;
        QByteArray content;
        int turnSeq = 0;
    };

    explicit CheckpointStore(QString connectionName);

    // Stores the file's current state unless this turn already has a snapshot of it.
    bool snapshot(const QString &sessionId, int turnSeq, const QString &absPath);
    // Snapshots of one turn (the state before that turn touched each file).
    QList<Snapshot> turn(const QString &sessionId, int turnSeq) const;
    QList<int> turnsWithChanges(const QString &sessionId) const;
    // Restores every file touched in turns >= fromTurnSeq to its state before the
    // earliest of those turns, then forgets those snapshots. Returns restored paths.
    QStringList rewind(const QString &sessionId, int fromTurnSeq);
    // Restores one file to its state before `turnSeq`.
    bool restoreFile(const QString &sessionId, int turnSeq, const QString &absPath);
    void forgetSession(const QString &sessionId);

    static bool writeState(const QString &absPath, bool existed, const QByteArray &content);

private:
    QString m_conn;
};

} // namespace skyrix
