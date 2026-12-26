#pragma once

#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "core/SessionStore.h"
#include "core/UsageStore.h"

#include <QUrl>

#include <functional>

namespace skyrix {

// Settings → Statistics and the status bar "tokens today" item.
class StatsController : public QObject {
    Q_OBJECT
    // Bumped on every recorded response so QML bindings re-query.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(qint64 tokensToday READ tokensToday NOTIFY revisionChanged)
    // Monthly budget for API sources in USD (0 = none). Plans through official CLIs don't count.
    Q_PROPERTY(double budget READ budget WRITE setBudget NOTIFY budgetChanged)

public:
    StatsController(QString dbConnection, QObject *parent = nullptr);

    int revision() const { return m_revision; }
    qint64 tokensToday() const;
    double budget() const;
    void setBudget(double usd);

    void record(const UsageRecord &r);
    // A model call told by an official CLI (again as its figures grow); many come in a row, so
    // the UI hears of them together.
    void recordCall(const UsageRecord &r);
    // The records changed underneath (UsageSync).
    void refresh();

    // Names for the ids in the usage records: a model's name as its source reports it
    // (empty = derive one from the id), a model source's name (empty = its id).
    void setModelNames(std::function<QString(const QString &provider, const QString &model)> f)
    {
        m_modelName = std::move(f);
    }
    void setProviderNames(std::function<QString(const QString &provider)> f)
    {
        m_providerName = std::move(f);
    }

    // days <= 0 means all time.
    Q_INVOKABLE QVariantMap summary(int days) const;
    Q_INVOKABLE QVariantList models(int days) const;
    Q_INVOKABLE QVariantList providers(int days) const;
    // Activity grid: 53 columns (weeks, Monday first) ending this week.
    // Each cell: { date, label, tokens, requests, level 0..4, future }.
    Q_INVOKABLE QVariantList heatmap() const;
    Q_INVOKABLE QVariantList monthLabels() const; // { column, label }
    // Usage by project folder: rows like models(), key = the folder ("" = no project).
    Q_INVOKABLE QVariantList projects(int days) const;
    // Bars for the usage chart: one per day, per week when the period is longer than 90 days,
    // per month past two years. Each: { unit, label, tick, input, output, tokens, requests, cost }.
    Q_INVOKABLE QVariantList daily(int days) const;
    // Writes every record of the period as CSV. Returns false when the file can't be written.
    Q_INVOKABLE bool exportCsv(int days, const QUrl &file) const;
    // This month's API spend against the budget:
    // { budget, spent, fraction, complete, level 0|80|100, month }.
    Q_INVOKABLE QVariantMap budgetState() const;

    // Dev only (--demo-usage): fills a *separate* database with sample rows for screenshots.
    void seedDemo();

signals:
    void revisionChanged();
    void budgetChanged();
    // The month's API spend passed 80 % or 100 % of the budget (once per level and month).
    void budgetWarning(int percent, double spent, double budget);

private:
    QDateTime since(int days) const;
    int budgetLevel(double fraction) const
    {
        return fraction >= 1 ? 100 : fraction >= 0.8 ? 80 : 0;
    }
    void checkBudget();
    // The models used, one entry per model and source however its id was written: the plan's
    // are named "Claude Opus 5.5", the API's "Opus 5.5".
    QList<std::pair<UsageGroup, QVariantMap>> modelGroups(int days) const;
    QTimer m_soon; // calls recorded, not told yet
    SessionStore m_settings;
    // {name, logo, monogram, vendor} of a model (or of a source when `model` is empty).
    QVariantMap identity(const QString &provider, const QString &model) const;
    std::function<QString(const QString &, const QString &)> m_modelName;
    std::function<QString(const QString &)> m_providerName;
    QString m_conn;
    UsageStore m_store;
    int m_revision = 0;
};

} // namespace skyrix
