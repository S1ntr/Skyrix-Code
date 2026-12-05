#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include "core/UsageStore.h"

#include <functional>

namespace skyrix {

// Settings → Statistics and the status bar "tokens today" item.
class StatsController : public QObject {
    Q_OBJECT
    // Bumped on every recorded response so QML bindings re-query.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(qint64 tokensToday READ tokensToday NOTIFY revisionChanged)

public:
    StatsController(QString dbConnection, QObject *parent = nullptr);

    int revision() const { return m_revision; }
    qint64 tokensToday() const;

    void record(const UsageRecord &r);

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

    // Dev only (--demo-usage): fills a *separate* database with sample rows for screenshots.
    void seedDemo();

signals:
    void revisionChanged();

private:
    QDateTime since(int days) const;
    // {name, logo, monogram, vendor} of a model (or of a source when `model` is empty).
    QVariantMap identity(const QString &provider, const QString &model) const;
    std::function<QString(const QString &, const QString &)> m_modelName;
    std::function<QString(const QString &)> m_providerName;
    QString m_conn;
    UsageStore m_store;
    int m_revision = 0;
};

} // namespace skyrix
