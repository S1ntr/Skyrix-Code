#include <QSignalSpy>
#include <QtTest>

#include "core/CommandRegistry.h"

using skyrix::Command;
using skyrix::CommandRegistry;

class TestCommandRegistry : public QObject {
    Q_OBJECT
private slots:
    void addRejectsDuplicatesAndEmpty()
    {
        CommandRegistry r;
        QVERIFY(r.add({"a", "Alpha", "Cat", ""}));
        QVERIFY(!r.add({"a", "Other", "Cat", ""}));
        QVERIFY(!r.add({"", "Empty", "Cat", ""}));
        QCOMPARE(r.rowCount(), 1);
    }

    void filterRanksAndHides()
    {
        CommandRegistry r;
        r.add({"settings", "Open Settings", "Preferences", ""});
        r.add({"sidebar", "Toggle Sidebar", "View", ""});
        r.add({"terminal", "Show Terminal", "View", ""});

        QSignalSpy countSpy(&r, &CommandRegistry::countChanged);
        r.setFilter("ts");
        QVERIFY(r.rowCount() >= 1);
        QCOMPARE(r.idAt(0), QStringLiteral("sidebar"));

        r.setFilter("zzz");
        QCOMPARE(r.rowCount(), 0);
        QVERIFY(countSpy.count() >= 1);

        r.setFilter("");
        QCOMPARE(r.rowCount(), 3);
        QCOMPARE(r.idAt(0), QStringLiteral("settings")); // insertion order kept when unfiltered
    }

    void matchesViaCategory()
    {
        CommandRegistry r;
        r.add({"theme.light", "Light", "Theme", ""});
        r.setFilter("theme li");
        QCOMPARE(r.rowCount(), 1);
    }

    void triggerEmitsOnlyForKnownIds()
    {
        CommandRegistry r;
        r.add({"x", "X", "C", ""});
        QSignalSpy spy(&r, &CommandRegistry::triggered);
        QVERIFY(r.trigger("x"));
        QVERIFY(!r.trigger("nope"));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("x"));
    }

    void roles()
    {
        CommandRegistry r;
        r.add({"x", "Title", "Cat", "Ctrl+X"});
        const QModelIndex i = r.index(0);
        QCOMPARE(r.data(i, CommandRegistry::TitleRole).toString(), QStringLiteral("Title"));
        QCOMPARE(r.data(i, CommandRegistry::ShortcutRole).toString(), QStringLiteral("Ctrl+X"));
        QVERIFY(r.roleNames().values().contains("commandId"));
    }
};

QTEST_APPLESS_MAIN(TestCommandRegistry)
#include "test_commandregistry.moc"
