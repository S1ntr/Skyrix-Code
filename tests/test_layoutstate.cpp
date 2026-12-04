#include <QTemporaryDir>
#include <QtTest>

#include "core/LayoutStateStore.h"

using skyrix::LayoutStateStore;

class TestLayoutState : public QObject {
    Q_OBJECT
private slots:
    void perProjectIsolation()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("layout.ini");
        LayoutStateStore s(file);

        s.setValue("leftVisible", false); // default project
        s.setProjectRoot(dir.filePath("projA"));
        QVERIFY(s.boolValue("leftVisible", true)); // projA has no value yet
        s.setValue("leftVisible", false);
        s.setValue("split", QByteArray("\x01\x02\x00\xff", 4));

        s.setProjectRoot(dir.filePath("projB"));
        QVERIFY(s.boolValue("leftVisible", true));

        s.setProjectRoot(dir.filePath("projA"));
        QVERIFY(!s.boolValue("leftVisible", true));
        s.sync();

        // Survives reload, binary values intact.
        LayoutStateStore reloaded(file);
        reloaded.setProjectRoot(dir.filePath("projA") + "/./");
        QVERIFY(!reloaded.boolValue("leftVisible", true));
        QCOMPARE(reloaded.value("split").toByteArray(), QByteArray("\x01\x02\x00\xff", 4));
        reloaded.setProjectRoot({});
        QVERIFY(!reloaded.boolValue("leftVisible", true));
    }

    void globalValuesShared()
    {
        QTemporaryDir dir;
        LayoutStateStore s(dir.filePath("layout.ini"));
        s.setGlobalValue("theme", "light");
        s.setProjectRoot(dir.filePath("x"));
        QCOMPARE(s.globalValue("theme").toString(), QStringLiteral("light"));
    }

    void normalizeRoot()
    {
        QCOMPARE(LayoutStateStore::normalizeRoot("  "), QString());
        QCOMPARE(LayoutStateStore::normalizeRoot("/a/b/../c/"), LayoutStateStore::normalizeRoot("/a/c"));
        QVERIFY(LayoutStateStore::groupFor({}) != LayoutStateStore::groupFor("/a"));
    }
};

QTEST_APPLESS_MAIN(TestLayoutState)
#include "test_layoutstate.moc"
