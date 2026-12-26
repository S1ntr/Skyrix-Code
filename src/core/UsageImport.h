#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

#include <atomic>
#include <optional>

#include "agent/AgentEvent.h"

namespace skyrix {

// The official CLIs write every model call they make into their own history, with the tokens
// the API reported for it: also the calls of a turn that was stopped, failed or cut off by a
// crash, and those of subagents. UsageImport reads these files (read only, never the
// credentials beside them) and brings the usage table in line with them, call by call. A call
// is stored under its id, so reading a file again never counts it twice.
namespace usageimport {

// One model call found in a CLI's history.
struct Call {
    QString id;         // unique across accounts and copies of the file
    QString cliSession; // the CLI conversation it belongs to (a subagent's: its parent's)
    QString model;      // as Skyrix records it
    QString cwd;
    QDateTime at;
    Usage usage;
    // A figure derived from totals, which a later look may correct: written as it is
    // (a call's own figures only ever grow).
    bool derived = false;
};

// Claude Code's transcript of one conversation (a .jsonl file).
struct ClaudeTranscript {
    // The CLI's running totals per model, as it saves them when a process ends. They include
    // calls the transcript does not list: refused attempts, compaction, web search helpers.
    struct Checkpoint {
        QDateTime at;             // of the last line before it
        qsizetype callsUntil = 0; // how many of `calls` come before it
        QMap<QString, Usage> totals;
    };
    QList<Call> calls;
    QList<Checkpoint> checkpoints;
    QSet<QString> toolIds; // its tool calls, to tell which Skyrix session it is
};
ClaudeTranscript readClaude(const QString &file, const QString &cliSession);
// What the checkpoints count beyond the listed calls (`calls` of the transcript, `others`:
// its subagents' calls and calls seen live only), one entry per checkpoint and model.
QList<Call> claudeExtras(const ClaudeTranscript &t, const QString &cliSession,
                         const QList<Call> &others);

QList<Call> readCodex(const QString &rolloutFile);
// nullopt: the database could not be read or has another shape.
std::optional<QList<Call>> readOpenCode(const QString &dbFile);
std::optional<QList<Call>> readAntigravity(const QString &dbFile);

struct Result {
    bool ok = false;
    int filesRead = 0;
    bool changed = false; // the totals are different now
};

// Reads what changed since the last run in the account folders below `dataDir`/accounts and
// those the database names, and updates the usage table of `dbPath`. Runs on any thread (it
// opens its own connection).
Result run(const QString &dbPath, const QString &dataDir, const std::atomic_bool *cancel = nullptr);

} // namespace usageimport
} // namespace skyrix
