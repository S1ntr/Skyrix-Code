#include "core/UsageStore.h"

#include <QHash>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>

namespace skyrix {

UsageStore::UsageStore(QString connectionName) : m_conn(std::move(connectionName)) {}

namespace {

QSqlQuery insertion(const QString &conn, const UsageRecord &r, const QString &onConflict)
{
    QSqlQuery q(QSqlDatabase::database(conn));
    q.prepare(QStringLiteral(
                  "INSERT INTO usage (at, day, provider, model, project, session, input_tokens, "
                  "output_tokens, cache_read_tokens, cache_write_tokens, cost_usd, call_id, "
                  "cli_session) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) ") +
              onConflict);
    const QDateTime at = (r.at.isValid() ? r.at : QDateTime::currentDateTime()).toLocalTime();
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
    q.addBindValue(r.callId.isEmpty() ? QVariant() : QVariant(r.callId));
    q.addBindValue(r.cliSession.isNull() ? QStringLiteral("") : r.cliSession);
    return q;
}

} // namespace

bool UsageStore::record(const UsageRecord &r) { return insertion(m_conn, r, {}).exec(); }

bool UsageStore::recordCall(const UsageRecord &r)
{
    if (r.callId.isEmpty())
        return false;
    return insertion(
               m_conn, r,
               QStringLiteral(
                   "ON CONFLICT(call_id) DO UPDATE SET "
                   "input_tokens = MAX(input_tokens, excluded.input_tokens), "
                   "output_tokens = MAX(output_tokens, excluded.output_tokens), "
                   "cache_read_tokens = MAX(cache_read_tokens, excluded.cache_read_tokens), "
                   "cache_write_tokens = MAX(cache_write_tokens, excluded.cache_write_tokens), "
                   "session = COALESCE(NULLIF(session, ''), excluded.session), "
                   "project = COALESCE(NULLIF(project, ''), excluded.project), "
                   "cli_session = COALESCE(NULLIF(cli_session, ''), excluded.cli_session)"))
        .exec();
}

bool UsageStore::setDerived(const UsageRecord &r)
{
    if (r.callId.isEmpty())
        return false;
    if (r.usage == Usage{}) {
        QSqlQuery q(QSqlDatabase::database(m_conn));
        q.prepare(QStringLiteral("DELETE FROM usage WHERE call_id = ?"));
        q.addBindValue(r.callId);
        return q.exec();
    }
    return insertion(m_conn, r,
                     QStringLiteral("ON CONFLICT(call_id) DO UPDATE SET "
                                    "input_tokens = excluded.input_tokens, "
                                    "output_tokens = excluded.output_tokens, "
                                    "cache_read_tokens = excluded.cache_read_tokens, "
                                    "cache_write_tokens = excluded.cache_write_tokens"))
        .exec();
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
    // The same model of a plan and of an API are two sources.
    QList<UsageGroup> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("SELECT model, provider, %1 FROM usage WHERE at >= ? "
                             "GROUP BY provider, model ORDER BY (SUM(input_tokens)+"
                             "SUM(output_tokens)+SUM(cache_read_tokens)+SUM(cache_write_tokens)) "
                             "DESC")
                  .arg(QLatin1String(kAggregates)));
    q.addBindValue(since.toMSecsSinceEpoch());
    q.exec();
    while (q.next())
        out.append({q.value(0).toString(), q.value(1).toString(), readTotals(q, 2)});
    return out;
}

QList<UsageGroup> UsageStore::byProvider(const QDateTime &since) const
{
    return grouped(QStringLiteral("provider"), since);
}

QList<UsageGroup> UsageStore::byProject(const QDateTime &since) const
{
    return grouped(QStringLiteral("COALESCE(project, '')"), since);
}

bool UsageStore::isPlanSource(const QString &provider)
{
    return provider.endsWith(QLatin1String("-subscription")) ||
           provider.startsWith(QLatin1String("sub:"));
}

std::pair<double, bool> UsageStore::apiSpend(const QDateTime &since) const
{
    double spent = 0;
    bool complete = true;
    for (const UsageGroup &g : byProvider(since)) {
        if (isPlanSource(g.key))
            continue;
        spent += g.totals.costUsd;
        complete = complete && g.totals.costComplete;
    }
    return {spent, complete};
}

QByteArray UsageStore::csv(const QDateTime &since) const
{
    auto field = [](const QString &v) {
        if (!v.contains(QLatin1Char(',')) && !v.contains(QLatin1Char('"')) &&
            !v.contains(QLatin1Char('\n')) && !v.contains(QLatin1Char('\r')))
            return v;
        return QLatin1Char('"') + QString(v).replace(QLatin1String("\""), QLatin1String("\"\"")) +
               QLatin1Char('"');
    };
    QByteArray out("time,provider,model,project,session,input_tokens,output_tokens,"
                   "cache_read_tokens,cache_write_tokens,cost_usd\r\n");
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT at, provider, model, project, session, input_tokens, output_tokens, "
              "cache_read_tokens, cache_write_tokens, cost_usd FROM usage WHERE at >= ? "
              "ORDER BY at");
    q.addBindValue(since.toMSecsSinceEpoch());
    if (!q.exec())
        return out;
    while (q.next()) {
        QStringList row{
            QDateTime::fromMSecsSinceEpoch(q.value(0).toLongLong()).toString(Qt::ISODate)};
        for (int i = 1; i <= 4; ++i)
            row << field(q.value(i).toString());
        for (int i = 5; i <= 8; ++i)
            row << QString::number(q.value(i).toLongLong());
        row << (q.value(9).isNull() ? QString() : QString::number(q.value(9).toDouble(), 'f', 6));
        out += row.join(QLatin1Char(',')).toUtf8() + "\r\n";
    }
    return out;
}

QDate UsageStore::firstDay() const
{
    QSqlQuery q(QSqlDatabase::database(m_conn));
    if (!q.exec(QStringLiteral("SELECT MIN(day) FROM usage")) || !q.next())
        return {};
    return QDate::fromString(q.value(0).toString(), Qt::ISODate);
}

QList<DailyUsage> UsageStore::daily(const QDate &from, const QDate &to) const
{
    QHash<QString, DailyUsage> found;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT day, COUNT(*), "
              "SUM(input_tokens+output_tokens+cache_read_tokens+cache_write_tokens), "
              "SUM(input_tokens+cache_read_tokens+cache_write_tokens), SUM(output_tokens), "
              "COALESCE(SUM(cost_usd),0) FROM usage WHERE day >= ? AND day <= ? GROUP BY day");
    q.addBindValue(from.toString(Qt::ISODate));
    q.addBindValue(to.toString(Qt::ISODate));
    if (q.exec()) {
        while (q.next()) {
            DailyUsage d;
            d.day = QDate::fromString(q.value(0).toString(), Qt::ISODate);
            d.requests = q.value(1).toLongLong();
            d.tokens = q.value(2).toLongLong();
            d.input = q.value(3).toLongLong();
            d.output = q.value(4).toLongLong();
            d.costUsd = q.value(5).toDouble();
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
