#include "app/StatsController.h"

#include "core/ModelNames.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlDatabase>

#include <algorithm>

namespace skyrix {

StatsController::StatsController(QString dbConnection, QObject *parent)
    : QObject(parent), m_settings(dbConnection), m_conn(dbConnection),
      m_store(std::move(dbConnection))
{
    m_soon.setSingleShot(true);
    m_soon.setInterval(500);
    connect(&m_soon, &QTimer::timeout, this, &StatsController::refresh);
}

namespace {
constexpr QLatin1StringView kBudgetKey("usage.budget");
constexpr QLatin1StringView kWarnedKey("usage.budget.warned"); // "yyyy-MM:<level>"
QDateTime monthStart()
{
    const QDate today = QDate::currentDate();
    return QDateTime(QDate(today.year(), today.month(), 1), QTime(0, 0));
}
} // namespace

double StatsController::budget() const
{
    return qMax(0.0, m_settings.setting(kBudgetKey).toDouble());
}

void StatsController::setBudget(double usd)
{
    usd = qMax(0.0, usd);
    if (qFuzzyCompare(usd + 1, budget() + 1))
        return;
    m_settings.setSetting(kBudgetKey, usd > 0 ? QString::number(usd, 'f', 2) : QString());
    // A new budget warns again from the level it starts at (no toast for the change itself).
    const QVariantMap s = budgetState();
    m_settings.setSetting(kWarnedKey, QDate::currentDate().toString(QStringLiteral("yyyy-MM")) +
                                          QLatin1Char(':') +
                                          QString::number(s.value("level").toInt()));
    emit budgetChanged();
}

QVariantMap StatsController::budgetState() const
{
    const double b = budget();
    const auto [spent, complete] = m_store.apiSpend(monthStart());
    const double fraction = b > 0 ? spent / b : 0.0;
    return {{"budget", b},
            {"spent", spent},
            {"fraction", fraction},
            {"complete", complete},
            {"level", b > 0 ? budgetLevel(fraction) : 0},
            {"month", QLocale().standaloneMonthName(QDate::currentDate().month())}};
}

void StatsController::checkBudget()
{
    const QVariantMap s = budgetState();
    const int level = s.value("level").toInt();
    if (level == 0)
        return;
    const QString month = QDate::currentDate().toString(QStringLiteral("yyyy-MM"));
    const QStringList warned = m_settings.setting(kWarnedKey).split(QLatin1Char(':'));
    const int done = warned.size() == 2 && warned[0] == month ? warned[1].toInt() : 0;
    if (level <= done)
        return;
    m_settings.setSetting(kWarnedKey, month + QLatin1Char(':') + QString::number(level));
    emit budgetWarning(level, s.value("spent").toDouble(), s.value("budget").toDouble());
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
        if (r.costUsd > 0 && !UsageStore::isPlanSource(r.provider) && budget() > 0)
            checkBudget();
    }
}

void StatsController::recordCall(const UsageRecord &r)
{
    if (m_store.recordCall(r) && !m_soon.isActive())
        m_soon.start();
}

void StatsController::refresh()
{
    ++m_revision;
    emit revisionChanged();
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
        name = usageModelName(model, name, UsageStore::isPlanSource(provider));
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
            {"cost", g.totals.costUsd},
            {"costComplete", g.totals.costComplete},
            {"share", grandTotal > 0 ? double(t) / double(grandTotal) : 0.0}};
}

// A project's initials for its statistics tile: "skyrix-code" → "SC".
QString projectMonogram(const QString &name)
{
    static const QRegularExpression sep(QStringLiteral("[\\s\\-_]+"));
    const QStringList words = name.split(sep, Qt::SkipEmptyParts);
    if (words.isEmpty())
        return QStringLiteral("?");
    if (words.size() == 1)
        return words[0].left(2).toUpper();
    return (words[0].left(1) + words[1].left(1)).toUpper();
}
} // namespace

QVariantList StatsController::projects(int days) const
{
    const qint64 total = m_store.totals(since(days)).totalTokens();
    QVariantList out;
    for (const UsageGroup &g : m_store.byProject(since(days))) {
        QString name = QFileInfo(g.key).fileName();
        if (name.isEmpty())
            name = g.key.isEmpty() ? tr("No project") : g.key;
        QVariantMap row =
            groupMap(g, total,
                     {{"name", name},
                      {"logo", QString()},
                      {"monogram", g.key.isEmpty() ? QStringLiteral("–") : projectMonogram(name)},
                      {"vendor", QString()}});
        row.insert("providerName", QDir::toNativeSeparators(g.key)); // the folder, under the name
        out.append(row);
    }
    return out;
}

QVariantList StatsController::daily(int days) const
{
    const QDate today = QDate::currentDate();
    QDate from = today.addDays(-(qMax(days, 1) - 1));
    if (days <= 0) {
        const QDate first = m_store.firstDay();
        from = first.isValid() && first < today ? first : today.addDays(-29);
    }
    const qint64 span = from.daysTo(today) + 1;
    enum { Day, Week, Month } unit = span <= 90 ? Day : span <= 730 ? Week : Month;
    const QLocale loc; // the UI language (LanguageController sets the default)
    const auto rows = m_store.daily(from, today);

    QVariantList out;
    DailyUsage acc;
    QDate bucketStart;
    auto flush = [&](const QDate &last) {
        QString label, tick;
        if (unit == Day) {
            label = loc.toString(bucketStart, tr("ddd, MMM d", "date format, e.g. Fri, Dec 5"));
            tick = loc.toString(bucketStart, tr("MMM d", "date format, e.g. Dec 5"));
        } else if (unit == Week) {
            label = loc.toString(bucketStart, tr("MMM d", "date format, e.g. Dec 5")) +
                    QStringLiteral(" – ") +
                    loc.toString(last, tr("MMM d", "date format, e.g. Dec 5"));
            tick = loc.toString(bucketStart, tr("MMM d", "date format, e.g. Dec 5"));
        } else {
            label = loc.toString(bucketStart, tr("MMMM yyyy", "date format, e.g. December 2026"));
            tick = loc.toString(bucketStart, tr("MMM yy", "date format, e.g. Dec 26"));
        }
        out.append(QVariantMap{{"unit", unit == Day    ? QStringLiteral("day")
                                        : unit == Week ? QStringLiteral("week")
                                                       : QStringLiteral("month")},
                               {"label", label},
                               {"tick", tick},
                               {"input", acc.input},
                               {"output", acc.output},
                               {"tokens", acc.tokens},
                               {"requests", acc.requests},
                               {"cost", acc.costUsd}});
        acc = {};
    };
    for (const DailyUsage &d : rows) {
        const bool starts = !bucketStart.isValid() || unit == Day ||
                            (unit == Week && d.day.dayOfWeek() == 1) ||
                            (unit == Month && d.day.day() == 1);
        if (starts) {
            if (bucketStart.isValid())
                flush(d.day.addDays(-1));
            bucketStart = d.day;
        }
        acc.input += d.input;
        acc.output += d.output;
        acc.tokens += d.tokens;
        acc.requests += d.requests;
        acc.costUsd += d.costUsd;
    }
    if (bucketStart.isValid())
        flush(today);
    return out;
}

bool StatsController::exportCsv(int days, const QUrl &file) const
{
    const QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (path.isEmpty())
        return false;
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return false;
    out.write(m_store.csv(since(days)));
    return out.commit();
}

QVariantMap StatsController::summary(int days) const
{
    const UsageTotals t = m_store.totals(since(days));
    const auto models = modelGroups(days);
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
    const QVariantMap topModel = models.isEmpty() ? QVariantMap() : models.first().second;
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
            {"topModel", models.isEmpty() ? QString() : models.first().first.key},
            {"topModelName", topModel.value("name")},
            {"topModelLogo", topModel.value("logo")},
            {"topModelMonogram", topModel.value("monogram")},
            {"topModelShare",
             models.isEmpty() || t.totalTokens() == 0
                 ? 0.0
                 : double(models.first().first.totals.totalTokens()) / double(t.totalTokens())},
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

QList<std::pair<UsageGroup, QVariantMap>> StatsController::modelGroups(int days) const
{
    QList<std::pair<UsageGroup, QVariantMap>> out;
    QHash<QString, qsizetype> at; // source and name → index in out
    for (const UsageGroup &g : m_store.byModel(since(days))) {
        const QVariantMap who = identity(g.provider, g.key);
        const QString key = g.provider + QLatin1Char('\n') + who.value("name").toString().toLower();
        const auto known = at.constFind(key);
        if (known == at.cend()) {
            at.insert(key, out.size());
            out.append({g, who});
            continue;
        }
        UsageTotals &t = out[*known].first.totals;
        t.requests += g.totals.requests;
        t.usage.inputTokens += g.totals.usage.inputTokens;
        t.usage.outputTokens += g.totals.usage.outputTokens;
        t.usage.cacheReadTokens += g.totals.usage.cacheReadTokens;
        t.usage.cacheWriteTokens += g.totals.usage.cacheWriteTokens;
        t.costUsd += g.totals.costUsd;
        t.costComplete = t.costComplete && g.totals.costComplete;
    }
    std::stable_sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
        return a.first.totals.totalTokens() > b.first.totals.totalTokens();
    });
    return out;
}

QVariantList StatsController::models(int days) const
{
    const qint64 total = m_store.totals(since(days)).totalTokens();
    QVariantList out;
    for (const auto &[g, who] : modelGroups(days)) {
        QVariantMap row = groupMap(g, total, who);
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
    const QLocale loc; // the UI language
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
    const QLocale loc;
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
    const QStringList projects = {QStringLiteral("C:/dev/skyrix-code"),
                                  QStringLiteral("C:/dev/website"),
                                  QStringLiteral("C:/dev/notes-api"), QString()};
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
            r.project = projects[qMin(rng->bounded(10) / 3, 3)];
            if (!UsageStore::isPlanSource(r.provider)) // sample prices, API sources only
                r.costUsd = (r.usage.inputTokens * 1.0 + r.usage.outputTokens * 5.0 +
                             r.usage.cacheReadTokens * 0.1) /
                            1e6;
            m_store.record(r);
        }
    }
    QSqlDatabase::database(m_conn).commit();
    if (budget() == 0)
        m_settings.setSetting(kBudgetKey, QStringLiteral("60.00"));
    ++m_revision;
    emit revisionChanged();
}

} // namespace skyrix
