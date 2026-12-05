#include "app/StatsController.h"

#include "core/ModelNames.h"

#include <QLocale>
#include <QRandomGenerator>
#include <QSqlDatabase>

#include <algorithm>

namespace skyrix {

StatsController::StatsController(QString dbConnection, QObject *parent)
    : QObject(parent), m_conn(dbConnection), m_store(std::move(dbConnection))
{
}

QDateTime StatsController::since(int days) const
{
    if (days <= 0)
        return QDateTime::fromMSecsSinceEpoch(0);
    return QDateTime(QDate::currentDate().addDays(-(days - 1)), QTime(0, 0));
}

qint64 StatsController::tokensToday() const { return m_store.totals(since(1)).totalTokens(); }

void StatsController::record(const UsageRecord &r)
{
    if (m_store.record(r)) {
        ++m_revision;
        emit revisionChanged();
    }
}

QVariantMap StatsController::identity(const QString &provider, const QString &model) const
{
    QString name;
    if (model.isEmpty()) {
        name = m_providerName ? m_providerName(provider) : QString();
        if (name.isEmpty())
            name = provider;
    } else {
        name = m_modelName ? m_modelName(provider, model) : QString();
        if (name.isEmpty())
            name = modelNameFromId(model);
    }
    const ModelVendor v = modelVendor(provider, model);
    return {
        {"name", name},
        {"logo", v.logo.isEmpty()
                     ? QString()
                     : QStringLiteral("qrc:/qt/qml/Skyrix/assets/providers/%1.svg").arg(v.logo)},
        {"monogram", v.monogram.isEmpty() ? monogramOf(name).left(2) : v.monogram},
        {"vendor", v.name}};
}

namespace {
QVariantMap groupMap(const UsageGroup &g, qint64 grandTotal, const QVariantMap &identity)
{
    const qint64 t = g.totals.totalTokens();
    return {{"key", g.key},
            {"name", identity.value("name")},
            {"logo", identity.value("logo")},
            {"monogram", identity.value("monogram")},
            {"vendor", identity.value("vendor")},
            {"provider", g.provider},
            {"requests", g.totals.requests},
            {"input", g.totals.usage.inputTokens},
            {"output", g.totals.usage.outputTokens},
            {"cacheRead", g.totals.usage.cacheReadTokens},
            {"cacheWrite", g.totals.usage.cacheWriteTokens},
            {"tokens", t},
            {"share", grandTotal > 0 ? double(t) / double(grandTotal) : 0.0}};
}
} // namespace

QVariantMap StatsController::summary(int days) const
{
    const UsageTotals t = m_store.totals(since(days));
    const auto models = m_store.byModel(since(days));
    const auto providers = m_store.byProvider(since(days));
    const auto grid = m_store.daily(QDate::currentDate().addDays(-370), QDate::currentDate());
    int active = 0, streak = 0;
    for (const DailyUsage &d : grid)
        if (d.requests > 0)
            ++active;
    for (auto it = grid.crbegin(); it != grid.crend(); ++it) {
        if (it->requests == 0) {
            if (it == grid.crbegin())
                continue; // today without activity yet does not break the streak
            break;
        }
        ++streak;
    }
    const QVariantMap topModel =
        models.isEmpty() ? QVariantMap() : identity(models.first().provider, models.first().key);
    const QVariantMap topProvider =
        providers.isEmpty() ? QVariantMap() : identity(providers.first().key, {});
    return {{"requests", t.requests},
            {"tokens", t.totalTokens()},
            {"input", t.usage.inputTokens},
            {"output", t.usage.outputTokens},
            {"cacheRead", t.usage.cacheReadTokens},
            {"cacheWrite", t.usage.cacheWriteTokens},
            {"cost", t.costUsd},
            {"costComplete", t.costComplete},
            {"topModel", models.isEmpty() ? QString() : models.first().key},
            {"topModelName", topModel.value("name")},
            {"topModelLogo", topModel.value("logo")},
            {"topModelMonogram", topModel.value("monogram")},
            {"topModelShare",
             models.isEmpty() || t.totalTokens() == 0
                 ? 0.0
                 : double(models.first().totals.totalTokens()) / double(t.totalTokens())},
            {"topProvider", providers.isEmpty() ? QString() : providers.first().key},
            {"topProviderName", topProvider.value("name")},
            {"topProviderLogo", topProvider.value("logo")},
            {"topProviderMonogram", topProvider.value("monogram")},
            {"topProviderShare",
             providers.isEmpty() || t.totalTokens() == 0
                 ? 0.0
                 : double(providers.first().totals.totalTokens()) / double(t.totalTokens())},
            {"activeDays", active},
            {"streak", streak}};
}

QVariantList StatsController::models(int days) const
{
    const qint64 total = m_store.totals(since(days)).totalTokens();
    QVariantList out;
    for (const UsageGroup &g : m_store.byModel(since(days))) {
        QVariantMap row = groupMap(g, total, identity(g.provider, g.key));
        row.insert("providerName", identity(g.provider, {}).value("name"));
        out.append(row);
    }
    return out;
}

QVariantList StatsController::providers(int days) const
{
    const qint64 total = m_store.totals(since(days)).totalTokens();
    QVariantList out;
    for (const UsageGroup &g : m_store.byProvider(since(days)))
        out.append(groupMap(g, total, identity(g.key, {})));
    return out;
}

QVariantList StatsController::heatmap() const
{
    const QDate today = QDate::currentDate();
    const QDate weekStart = today.addDays(-(today.dayOfWeek() - 1)); // Monday
    const QDate first = weekStart.addDays(-52 * 7);
    const auto days = m_store.daily(first, today);

    // Levels by quartiles of active days, like GitHub's contribution graph.
    QList<qint64> active;
    for (const DailyUsage &d : days)
        if (d.tokens > 0)
            active.append(d.tokens);
    std::sort(active.begin(), active.end());
    auto q = [&](double p) {
        return active.isEmpty() ? 0
                                : active.at(qMin(qsizetype(p * active.size()), active.size() - 1));
    };
    const qint64 q1 = q(0.25), q2 = q(0.5), q3 = q(0.75);

    QVariantList out;
    const QLocale loc(QLocale::English); // UI language; follows app localisation later
    for (int i = 0; i < 53 * 7; ++i) {
        const QDate d = first.addDays(i);
        const bool future = d > today;
        qint64 tokens = 0, requests = 0;
        if (!future && i < days.size()) {
            tokens = days[i].tokens;
            requests = days[i].requests;
        }
        int level = 0;
        if (tokens > 0)
            level = tokens <= q1 ? 1 : tokens <= q2 ? 2 : tokens <= q3 ? 3 : 4;
        out.append(QVariantMap{{"date", d.toString(Qt::ISODate)},
                               {"label", loc.toString(d, QLocale::LongFormat)},
                               {"tokens", tokens},
                               {"requests", requests},
                               {"level", level},
                               {"future", future}});
    }
    return out;
}

QVariantList StatsController::monthLabels() const
{
    const QDate today = QDate::currentDate();
    const QDate first = today.addDays(-(today.dayOfWeek() - 1)).addDays(-52 * 7);
    QVariantList out;
    int lastMonth = -1;
    const QLocale loc(QLocale::English);
    for (int w = 0; w < 53; ++w) {
        const QDate d = first.addDays(w * 7);
        if (d.month() != lastMonth) {
            if (lastMonth != -1 || d.day() <= 7)
                out.append(QVariantMap{
                    {"column", w},
                    {"label", loc.standaloneMonthName(d.month(), QLocale::ShortFormat)}});
            lastMonth = d.month();
        }
    }
    return out;
}

void StatsController::seedDemo()
{
    auto *rng = QRandomGenerator::global();
    const QList<QPair<QString, QString>> models = {{"claude-subscription", "claude-opus-5-5"},
                                                   {"anthropic", "claude-sonnet-5-5"},
                                                   {"anthropic", "claude-haiku-5-5"},
                                                   {"openrouter", "deepseek/deepseek-chat-v3"},
                                                   {"google", "gemini-2.5-pro"}};
    const QList<int> weights = {50, 25, 12, 8, 5};
    const QDate today = QDate::currentDate();
    QSqlDatabase::database(m_conn).transaction();
    for (int back = 300; back >= 0; --back) {
        const QDate day = today.addDays(-back);
        if (day.dayOfWeek() >= 6 && rng->bounded(100) < 70)
            continue;
        if (rng->bounded(100) < 18)
            continue;
        const int calls = 2 + rng->bounded(back < 60 ? 40 : 18);
        for (int c = 0; c < calls; ++c) {
            int pick = rng->bounded(100), idx = 0, acc = 0;
            for (; idx < weights.size(); ++idx) {
                acc += weights[idx];
                if (pick < acc)
                    break;
            }
            UsageRecord r;
            r.at = QDateTime(day, QTime(9 + rng->bounded(10), rng->bounded(60)));
            r.provider = models[idx].first;
            r.model = models[idx].second;
            r.usage.inputTokens = 2000 + rng->bounded(30000);
            r.usage.outputTokens = 300 + rng->bounded(6000);
            r.usage.cacheReadTokens = rng->bounded(80000);
            r.usage.cacheWriteTokens = rng->bounded(4000);
            m_store.record(r);
        }
    }
    QSqlDatabase::database(m_conn).commit();
    ++m_revision;
    emit revisionChanged();
}

} // namespace skyrix
