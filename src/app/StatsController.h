#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include "core/UsageStore.h"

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
    QString m_conn;
    UsageStore m_store;
    int m_revision = 0;
};

} // namespace skyrix
