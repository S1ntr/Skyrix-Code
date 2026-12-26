#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "app/StatsController.h"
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
        QCOMPARE(store.firstDay(), now.addDays(-40).date());
    }

    void projectsSpendAndCsv()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("t.db"), "usage-test-2");
        QVERIFY(db.isOpen());
        UsageStore store(db.connectionName());
        const QDateTime now = QDateTime::currentDateTime();
        auto rec = [&](QString provider, QString project, double cost) {
            UsageRecord r;
            r.at = now;
            r.provider = provider;
            r.model = QStringLiteral("m");
            r.project = project;
            r.usage.inputTokens = 100;
            r.usage.outputTokens = 10;
            r.costUsd = cost;
            QVERIFY(store.record(r));
        };
        rec("anthropic", "C:/p/one", 1.5);
        rec("anthropic", "C:/p/one", 0.5);
        rec("claude-subscription", "C:/p/two", 3.0); // a plan: no bill
        rec("openrouter", "", -1);                   // no price reported

        const auto projects = store.byProject(now.addDays(-1));
        QCOMPARE(projects.size(), 3);
        QCOMPARE(projects.first().key, QStringLiteral("C:/p/one"));
        QCOMPARE(projects.first().totals.requests, 2);

        const auto [spent, complete] = store.apiSpend(now.addDays(-1));
        QCOMPARE(spent, 2.0);
        QVERIFY(!complete);

        const QList<QByteArray> lines = store.csv(now.addDays(-1)).split('\n');
        QCOMPARE(lines.size(), 6); // header + 4 rows + the empty tail after the last CRLF
        QVERIFY(lines[0].startsWith("time,provider,model,project"));
        int anthropic = 0, unpriced = 0;
        for (const QByteArray &l : lines) {
            anthropic += l.contains(",anthropic,m,C:/p/one,") ? 1 : 0;
            unpriced += l.contains(",openrouter,") && l.trimmed().endsWith(",") ? 1 : 0;
        }
        QCOMPARE(anthropic, 2);
        QCOMPARE(unpriced, 1); // unknown cost = empty field
    }

    void dailyBarsBudgetAndExport()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("t.db"), "usage-test-3");
        QVERIFY(db.isOpen());
        StatsController stats(db.connectionName());
        QSignalSpy warnings(&stats, &StatsController::budgetWarning);
        auto rec = [&](QDateTime at, double cost) {
            UsageRecord r;
            r.at = at;
            r.provider = QStringLiteral("anthropic");
            r.model = QStringLiteral("m");
            r.usage.inputTokens = 100;
            r.usage.outputTokens = 20;
            r.costUsd = cost;
            stats.record(r);
        };
        const QDateTime now = QDateTime::currentDateTime();
        rec(now, 1.0);

        // Bars: days up to 90, then weeks.
        QCOMPARE(stats.daily(7).size(), 7);
        QCOMPARE(stats.daily(30).last().toMap().value("output").toLongLong(), 20);
        const int weeks = stats.daily(365).size();
        QVERIFY(weeks >= 52 && weeks <= 54);
        qint64 sum = 0;
        for (const QVariant &b : stats.daily(365))
            sum += b.toMap().value("tokens").toLongLong();
        QCOMPARE(sum, 120);

        // Budget: no warning without one, then once at 80 % and once at 100 %.
        QCOMPARE(warnings.count(), 0);
        stats.setBudget(10);
        QCOMPARE(stats.budget(), 10.0);
        QCOMPARE(stats.budgetState().value("spent").toDouble(), 1.0);
        rec(now, 7.5); // 8.5 of 10
        QCOMPARE(warnings.count(), 1);
        QCOMPARE(warnings.last().at(0).toInt(), 80);
        rec(now, 0.1); // still 80 %: no second toast
        QCOMPARE(warnings.count(), 1);
        rec(now, 2.0); // past the budget
        QCOMPARE(warnings.count(), 2);
        QCOMPARE(warnings.last().at(0).toInt(), 100);
        QCOMPARE(stats.budgetState().value("level").toInt(), 100);
        // A higher budget starts from its own level and warns when that is crossed again.
        stats.setBudget(100);
        QCOMPARE(stats.budgetState().value("level").toInt(), 0);
        rec(now, 85);
        QCOMPARE(warnings.count(), 3);
        stats.setBudget(0);
        QCOMPARE(stats.budgetState().value("level").toInt(), 0);

        // By project and CSV export.
        QCOMPARE(stats.projects(30).first().toMap().value("name").toString(),
                 QStringLiteral("No project"));
        const QString csv = dir.filePath("usage.csv");
        QVERIFY(stats.exportCsv(30, QUrl::fromLocalFile(csv)));
        QFile f(csv);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().startsWith("time,provider"));
        QVERIFY(!stats.exportCsv(30, QUrl()));
    }

    void oneRowPerModelAndSource()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("t.db"), "usage-test-4");
        QVERIFY(db.isOpen());
        StatsController stats(db.connectionName());
        stats.setModelNames([](const QString &, const QString &model) {
            return model.startsWith("sub:") ? QStringLiteral("Opus 5.6") : QString();
        });
        const auto rec = [&](const char *provider, const char *model, int in) {
            UsageRecord r;
            r.at = QDateTime::currentDateTime();
            r.provider = QString::fromLatin1(provider);
            r.model = QString::fromLatin1(model);
            r.usage.inputTokens = in;
            stats.record(r);
        };
        rec("claude-subscription", "claude-opus-5-6", 100);
        rec("claude-subscription", "sub:claude:claude-opus-5-6", 50);
        rec("anthropic", "claude-opus-5-6", 120);
        const QVariantList rows = stats.models(30);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].toMap()["name"].toString(), "Claude Opus 5.6");
        QCOMPARE(rows[0].toMap()["tokens"].toInt(), 150);
        QCOMPARE(rows[1].toMap()["name"].toString(), "Opus 5.6");
        QCOMPARE(rows[1].toMap()["tokens"].toInt(), 120);
        QCOMPARE(stats.summary(30)["topModelName"].toString(), "Claude Opus 5.6");
    }
};

QTEST_GUILESS_MAIN(TestUsage)
#include "test_usage.moc"
