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
};

struct UsageTotals {
    qint64 requests = 0;
    Usage usage;
    double costUsd = 0;
    bool costComplete = true; // false when some records had unknown cost
    qint64 totalTokens() const
    {
        return usage.inputTokens + usage.outputTokens + usage.cacheReadTokens + usage.cacheWriteTokens;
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
};

// Every model response is recorded here (one row per API call). Backed by SQLite.
class UsageStore {
public:
    // connectionName: an open QSqlDatabase connection (see Database).
    explicit UsageStore(QString connectionName);

    bool record(const UsageRecord &r);
    UsageTotals totals(const QDateTime &since) const;
    QList<UsageGroup> byModel(const QDateTime &since) const;
    QList<UsageGroup> byProvider(const QDateTime &since) const;
    // One entry per calendar day from `from` to `to` inclusive (zeros included).
    QList<DailyUsage> daily(const QDate &from, const QDate &to) const;

private:
    QList<UsageGroup> grouped(const QString &column, const QDateTime &since) const;
    QString m_conn;
};

} // namespace skyrix
