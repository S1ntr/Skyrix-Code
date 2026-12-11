#include <QtTest>

#include "core/SettingsIndex.h"

using namespace skyrix;

class TestSettingsIndex : public QObject {
    Q_OBJECT

private:
    static bool has(const QList<SettingsHit> &hits, const QString &page, const QString &anchor)
    {
        for (const SettingsHit &h : hits)
            if (h.entry.page == page && h.entry.anchor == anchor)
                return true;
        return false;
    }

private slots:
    void everyPageIsFound()
    {
        SettingsIndex index;
        QVERIFY(has(index.search("permissions"), "permissions", ""));
        QVERIFY(has(index.search("perm"), "permissions", ""));
        QVERIFY(has(index.search("advanced"), "advanced", ""));
    }
    void emptyQueryFindsNothing()
    {
        SettingsIndex index;
        QVERIFY(index.search(QString()).isEmpty());
        QVERIFY(index.search(QStringLiteral("   ")).isEmpty());
    }

    void themeOpensAppearance()
    {
        SettingsIndex index;
        const auto hits = index.search(QStringLiteral("theme"));
        QVERIFY(!hits.isEmpty());
        QCOMPARE(hits.first().entry.page, QStringLiteral("appearance"));
        QCOMPARE(hits.first().entry.anchor, QStringLiteral("theme"));
        QCOMPARE(hits.first().pageLabel, QStringLiteral("Appearance"));
    }

    void terminalFont()
    {
        SettingsIndex index;
        const auto hits = index.search(QStringLiteral("terminal font"));
        QVERIFY(!hits.isEmpty());
        QCOMPARE(hits.first().entry.anchor, QStringLiteral("terminal-font"));
    }

    void fiveHourFindsLimits()
    {
        SettingsIndex index;
        const auto hits = index.search(QStringLiteral("5-hour"));
        QVERIFY(!hits.isEmpty());
        QCOMPARE(hits.first().entry.label, QStringLiteral("5-hour limit"));
        QVERIFY(has(hits, QStringLiteral("statusbar"), QStringLiteral("status:claude")));
        // Same place with other words.
        QCOMPARE(index.search(QStringLiteral("5h")).first().entry.page,
                 QStringLiteral("subscriptions"));
        QCOMPARE(index.search(QStringLiteral("5 hour")).first().entry.label,
                 QStringLiteral("5-hour limit"));
    }

    void braveIsAWebSearchProvider()
    {
        SettingsIndex index;
        const auto hits = index.search(QStringLiteral("brave"));
        QVERIFY(!hits.isEmpty());
        QCOMPARE(hits.first().entry.page, QStringLiteral("search"));
        QCOMPARE(hits.first().entry.anchor, QStringLiteral("provider:brave"));
    }

    void pageRanksAboveItsOptions()
    {
        SettingsIndex index;
        const auto hits = index.search(QStringLiteral("skills"));
        QVERIFY(hits.size() > 1);
        QCOMPARE(hits.first().entry.page, QStringLiteral("skills"));
        QVERIFY(hits.first().entry.isPage());
        QVERIFY(has(hits, QStringLiteral("skills"), QStringLiteral("folder")));
    }

    void allWordsMustMatch()
    {
        SettingsIndex index;
        const auto hits = index.search(QStringLiteral("weekly limit"));
        QVERIFY(!hits.isEmpty());
        QCOMPARE(hits.first().entry.label, QStringLiteral("Weekly limit"));
        QVERIFY(index.search(QStringLiteral("brave zzzz")).isEmpty());
    }

    void caseInsensitiveAndPrefix()
    {
        SettingsIndex index;
        QCOMPARE(index.search(QStringLiteral("APPEAR")).first().entry.page,
                 QStringLiteral("appearance"));
        QCOMPARE(index.search(QStringLiteral("stat")).first().entry.page,
                 QStringLiteral("statusbar"));
    }

    void runTimeSourcesAreReadOnEverySearch()
    {
        SettingsIndex index;
        QStringList skills;
        index.addSource([&skills] {
            QList<SettingsEntry> out;
            for (const QString &s : skills)
                out.append({QStringLiteral("skills"), QStringLiteral("skill:") + s, s, {}});
            return out;
        });
        QVERIFY(!has(index.search(QStringLiteral("taste")), QStringLiteral("skills"),
                     QStringLiteral("skill:taste-skill")));
        skills << QStringLiteral("taste-skill");
        const auto hits = index.search(QStringLiteral("taste"));
        QVERIFY(!hits.isEmpty());
        QCOMPARE(hits.first().entry.anchor, QStringLiteral("skill:taste-skill"));
        QCOMPARE(hits.first().pageLabel, QStringLiteral("Skills"));
    }

    void duplicatesCollapseAndLimitHolds()
    {
        SettingsIndex index;
        index.addSource([] { return SettingsIndex::providerEntries(); }); // same as the catalog
        const auto hits = index.search(QStringLiteral("brave"));
        int brave = 0;
        for (const SettingsHit &h : hits)
            brave += h.entry.anchor == QLatin1String("provider:brave");
        QCOMPARE(brave, 1);
        QCOMPARE(index.search(QStringLiteral("a"), 3).size(), 3);
    }
};

QTEST_GUILESS_MAIN(TestSettingsIndex)
#include "test_settings_index.moc"
