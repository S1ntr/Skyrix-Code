#pragma once

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QString>

#include "agent/AgentEvent.h"

namespace skyrix {

struct UsageRecord {
    QDateTime at;
    QString provider;
    QString model;
    QString project;
    QString session;
    Usage usage;
    double costUsd = -1; // < 0: unknown (provider did not report a price)
    // A model call an official CLI made: its id, and the CLI's conversation it is in.
    QString callId;
    QString cliSession;
};

struct UsageTotals {
    qint64 requests = 0;
    Usage usage;
    double costUsd = 0;
    bool costComplete = true; // false when some records had unknown cost
    qint64 totalTokens() const
    {
        return usage.inputTokens + usage.outputTokens + usage.cacheReadTokens +
               usage.cacheWriteTokens;
    }
};

struct UsageGroup {
    QString key; // model id or provider id
    QString provider;
    UsageTotals totals;
};

struct DailyUsage {
    QDate day;
    qint64 tokens = 0;
    qint64 requests = 0;
    qint64 input = 0; // input + cache read + cache write
    qint64 output = 0;
    double costUsd = 0; // over the records with a known cost
};

// Every model response is recorded here (one row per API call). Backed by SQLite.
class UsageStore {
public:
    // connectionName: an open QSqlDatabase connection (see Database).
    explicit UsageStore(QString connectionName);

    bool record(const UsageRecord &r);
    // A call known by its id: counted once however often it is reported, with the highest
    // figures seen (a call reports its input first and its output at the end).
    bool recordCall(const UsageRecord &r);
    // A figure worked out from totals, under an id of its own: replaces the one before,
    // nothing left removes it.
    bool setDerived(const UsageRecord &r);
    UsageTotals totals(const QDateTime &since) const;
    QList<UsageGroup> byModel(const QDateTime &since) const;
    QList<UsageGroup> byProvider(const QDateTime &since) const;
    QList<UsageGroup> byProject(const QDateTime &since) const; // key = the project's folder
    // Spend reported by API sources since `since` (official CLI sources run on a plan, their
    // cost is no bill): {spent, complete = no API record without a price}.
    std::pair<double, bool> apiSpend(const QDateTime &since) const;
    // Every record since `since` as CSV (header row first; RFC 4180 quoting).
    QByteArray csv(const QDateTime &since) const;
    // Official CLI sources (a plan, not a bill): their provider ids.
    static bool isPlanSource(const QString &provider);
    // One entry per calendar day from `from` to `to` inclusive (zeros included).
    QList<DailyUsage> daily(const QDate &from, const QDate &to) const;
    // The first day with a record (invalid when there is none).
    QDate firstDay() const;

private:
    QList<UsageGroup> grouped(const QString &column, const QDateTime &since) const;
    QString m_conn;
};

} // namespace skyrix
