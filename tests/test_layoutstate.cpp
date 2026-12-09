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

    void sessionLayouts()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("layout.ini");
        {
            LayoutStateStore s(file);
            QVERIFY(s.sessionLayout("s1").isEmpty()); // never opened anything
            s.setSessionLayout("s1", "[{\"panels\":[{\"id\":\"browser\"}]}]", true);
            s.setSessionLayout("draft:p/1", "[]", false);
            s.setSessionLayout(QString(), "[]", true); // no session: nothing stored
            s.setProjectRoot(dir.filePath("other"));   // sessions are not per project
            QCOMPARE(s.sessionLayout("s1").value("open").toBool(), true);
            s.moveSessionLayout("draft:p/1", "s2");
            QVERIFY(s.sessionLayout("draft:p/1").isEmpty());
            QCOMPARE(s.sessionLayout("s2").value("panels").toString(), QString("[]"));
            QCOMPARE(s.sessionLayout("s2").value("open").toBool(), false);
            s.sync();
        }
        LayoutStateStore s(file);
        QCOMPARE(s.sessionLayout("s1").value("panels").toString(),
                 QString("[{\"panels\":[{\"id\":\"browser\"}]}]"));
        s.forgetSessionLayout("s1");
        QVERIFY(s.sessionLayout("s1").isEmpty());
        for (int i = 0; i < LayoutStateStore::kMaxSessionLayouts + 5; ++i)
            s.setSessionLayout(QString("x%1").arg(i), "[]", false);
        QVERIFY(!s.sessionLayout(QString("x%1").arg(LayoutStateStore::kMaxSessionLayouts + 4))
                     .isEmpty());
    }

    void normalizeRoot()
    {
        QCOMPARE(LayoutStateStore::normalizeRoot("  "), QString());
        QCOMPARE(LayoutStateStore::normalizeRoot("/a/b/../c/"),
                 LayoutStateStore::normalizeRoot("/a/c"));
        QVERIFY(LayoutStateStore::groupFor({}) != LayoutStateStore::groupFor("/a"));
    }
};

QTEST_APPLESS_MAIN(TestLayoutState)
#include "test_layoutstate.moc"
