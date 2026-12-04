#include "core/UsageStore.h"

#include <QHash>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>

namespace skyrix {

UsageStore::UsageStore(QString connectionName) : m_conn(std::move(connectionName)) {}

bool UsageStore::record(const UsageRecord &r)
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("INSERT INTO usage (at, day, provider, model, project, session, input_tokens, "
              "output_tokens, cache_read_tokens, cache_write_tokens, cost_usd) "
              "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    const QDateTime at = r.at.isValid() ? r.at : QDateTime::currentDateTime();
    q.addBindValue(at.toMSecsSinceEpoch());
    q.addBindValue(at.date().toString(Qt::ISODate)); // local calendar day
    q.addBindValue(r.provider);
    q.addBindValue(r.model);
    q.addBindValue(r.project);
    q.addBindValue(r.session);
    q.addBindValue(r.usage.inputTokens);
    q.addBindValue(r.usage.outputTokens);
    q.addBindValue(r.usage.cacheReadTokens);
    q.addBindValue(r.usage.cacheWriteTokens);
    q.addBindValue(r.costUsd >= 0 ? QVariant(r.costUsd) : QVariant());
    return q.exec();
}

namespace {
UsageTotals readTotals(QSqlQuery &q, int offset)
{
    UsageTotals t;
    t.requests = q.value(offset).toLongLong();
    t.usage.inputTokens = q.value(offset + 1).toLongLong();
    t.usage.outputTokens = q.value(offset + 2).toLongLong();
    t.usage.cacheReadTokens = q.value(offset + 3).toLongLong();
    t.usage.cacheWriteTokens = q.value(offset + 4).toLongLong();
    t.costUsd = q.value(offset + 5).toDouble();
    t.costComplete = q.value(offset + 6).toLongLong() == 0;
    return t;
}
const char *kAggregates =
    "COUNT(*), COALESCE(SUM(input_tokens),0), COALESCE(SUM(output_tokens),0), "
    "COALESCE(SUM(cache_read_tokens),0), COALESCE(SUM(cache_write_tokens),0), "
    "COALESCE(SUM(cost_usd),0), COALESCE(SUM(CASE WHEN cost_usd IS NULL THEN 1 ELSE 0 END),0)";
} // namespace

UsageTotals UsageStore::totals(const QDateTime &since) const
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT %1 FROM usage WHERE at >= ?").arg(QLatin1String(kAggregates)));
    q.addBindValue(since.toMSecsSinceEpoch());
    if (!q.exec() || !q.next())
        return {};
    return readTotals(q, 0);
}

QList<UsageGroup> UsageStore::grouped(const QString &column, const QDateTime &since) const
{
    QList<UsageGroup> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT %1, MIN(provider), %2 FROM usage WHERE at >= ? GROUP BY %1 "
                             "ORDER BY (SUM(input_tokens)+SUM(output_tokens)+SUM(cache_read_tokens)"
                             "+SUM(cache_write_tokens)) DESC")
                  .arg(column, QLatin1String(kAggregates)));
    q.addBindValue(since.toMSecsSinceEpoch());
    if (!q.exec())
        return out;
    while (q.next()) {
        UsageGroup g;
        g.key = q.value(0).toString();
        g.provider = q.value(1).toString();
        g.totals = readTotals(q, 2);
        out.append(g);
    }
    return out;
}

QList<UsageGroup> UsageStore::byModel(const QDateTime &since) const
{
    return grouped(QStringLiteral("model"), since);
}

QList<UsageGroup> UsageStore::byProvider(const QDateTime &since) const
{
    return grouped(QStringLiteral("provider"), since);
}

QList<DailyUsage> UsageStore::daily(const QDate &from, const QDate &to) const
{
    QHash<QString, DailyUsage> found;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT day, COUNT(*), SUM(input_tokens+output_tokens+cache_read_tokens+cache_write_tokens) "
              "FROM usage WHERE day >= ? AND day <= ? GROUP BY day");
    q.addBindValue(from.toString(Qt::ISODate));
    q.addBindValue(to.toString(Qt::ISODate));
    if (q.exec()) {
        while (q.next()) {
            DailyUsage d;
            d.day = QDate::fromString(q.value(0).toString(), Qt::ISODate);
            d.requests = q.value(1).toLongLong();
            d.tokens = q.value(2).toLongLong();
            found.insert(q.value(0).toString(), d);
        }
    }
    QList<DailyUsage> out;
    for (QDate d = from; d <= to; d = d.addDays(1)) {
        DailyUsage e = found.value(d.toString(Qt::ISODate));
        e.day = d;
        out.append(e);
    }
    return out;
}

} // namespace skyrix
