#include <QTemporaryDir>
#include <QtTest>

#include "core/Database.h"
#include "core/UsageStore.h"

using namespace skyrix;

class TestUsage : public QObject {
    Q_OBJECT
private slots:
    void recordsAndAggregates()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("t.db"), "usage-test");
        QVERIFY(db.isOpen());
        UsageStore store(db.connectionName());
        const QDateTime now = QDateTime::currentDateTime();
        auto rec = [&](QString provider, QString model, qint64 in, qint64 out, QDateTime at) {
            UsageRecord r;
            r.at = at;
            r.provider = provider;
            r.model = model;
            r.usage.inputTokens = in;
            r.usage.outputTokens = out;
            r.usage.cacheReadTokens = 10;
            QVERIFY(store.record(r));
        };
        rec("anthropic", "claude-opus-5-5", 1000, 200, now);
        rec("anthropic", "claude-opus-5-5", 500, 100, now.addDays(-1));
        rec("google", "gemini-2.5-pro", 100, 50, now.addDays(-40));

        const UsageTotals all = store.totals(QDateTime::fromMSecsSinceEpoch(0));
        QCOMPARE(all.requests, 3);
        QCOMPARE(all.usage.inputTokens, 1600);
        QCOMPARE(all.totalTokens(), 1600 + 350 + 30);
        QVERIFY(!all.costComplete); // no prices reported

        const UsageTotals week = store.totals(now.addDays(-7));
        QCOMPARE(week.requests, 2);

        const auto models = store.byModel(QDateTime::fromMSecsSinceEpoch(0));
        QCOMPARE(models.size(), 2);
        QCOMPARE(models.first().key, QStringLiteral("claude-opus-5-5"));
        QCOMPARE(models.first().provider, QStringLiteral("anthropic"));

        const auto days = store.daily(now.date().addDays(-2), now.date());
        QCOMPARE(days.size(), 3);
        QCOMPARE(days[0].requests, 0);
        QCOMPARE(days[1].requests, 1);
        QCOMPARE(days[2].tokens, 1000 + 200 + 10);
    }
};

QTEST_GUILESS_MAIN(TestUsage)
#include "test_usage.moc"
