#include <QtTest>

#include "core/PanelLayout.h"

using skyrix::PanelLayout;

class TestPanelLayout : public QObject {
    Q_OBJECT

    static QRect rect(const PanelLayout &l, const QString &id, int w = 801, int h = 601)
    {
        const QVariantMap r = l.arrange(w, h).value("panels").toMap().value(id).toMap();
        return {r.value("x").toInt(), r.value("y").toInt(), r.value("width").toInt(),
                r.value("height").toInt()};
    }

private slots:
    void opensBelowThenBeside()
    {
        PanelLayout l;
        l.open("browser");
        QCOMPARE(rect(l, "browser"), QRect(0, 0, 801, 601));
        l.open("files");
        QCOMPARE(rect(l, "browser"), QRect(0, 0, 801, 300));
        QCOMPARE(rect(l, "files"), QRect(0, 301, 801, 300));
        l.open("files"); // open already: nothing changes
        QCOMPARE(l.panels(), QStringList({"browser", "files"}));
        l.open("terminal");
        QCOMPARE(l.columns(), 2);
        QCOMPARE(rect(l, "browser"), QRect(0, 0, 400, 300));
        QCOMPARE(rect(l, "terminal"), QRect(401, 0, 400, 601));
        l.open("editor");
        QCOMPARE(rect(l, "editor"), QRect(401, 301, 400, 300));
        l.open("session");
        QCOMPARE(l.columns(), 3);
        QCOMPARE(l.arrange(1200, 600).value("handles").toList().size(), 4);
    }

    void closingGivesTheSpaceBack()
    {
        PanelLayout l;
        for (const char *id : {"a", "b", "c"})
            l.open(id);
        l.close("b");
        QCOMPARE(rect(l, "a"), QRect(0, 0, 400, 601));
        l.open("d"); // the last column has room
        QCOMPARE(rect(l, "d"), QRect(401, 301, 400, 300));
        l.close("a");
        QCOMPARE(l.columns(), 1);
        l.close("c");
        l.close("d");
        QVERIFY(l.panels().isEmpty());
        QVERIFY(l.arrange(800, 600).value("panels").toMap().isEmpty());
    }

    void narrowWindowStacksWithoutForgetting()
    {
        PanelLayout l;
        for (const char *id : {"a", "b", "c", "d"})
            l.open(id);
        l.setMaxColumns(1);
        QCOMPARE(l.columns(), 1);
        int bottom = -1;
        for (const char *id : {"a", "b", "c", "d"}) {
            const QRect r = rect(l, id);
            QCOMPARE(r.width(), 801);
            QVERIFY(r.height() >= PanelLayout::kMinHeight);
            QCOMPARE(r.y(), bottom + 1);
            bottom = r.y() + r.height();
        }
        QCOMPARE(bottom, 601);
        l.setMaxColumns(3);
        QCOMPARE(rect(l, "c"), QRect(401, 0, 400, 300));
    }

    void resizeKeepsMinimumsAndRatios()
    {
        PanelLayout l;
        for (const char *id : {"a", "b", "c"})
            l.open(id);
        l.resizeRow("a", 200, 601);
        QCOMPARE(rect(l, "a").height(), 200);
        l.resizeRow("a", -50, 601);
        QCOMPARE(rect(l, "a").height(), PanelLayout::kMinHeight);
        l.resizeRow("a", 200, 601);
        QCOMPARE(rect(l, "a", 801, 1201).height(), 400); // twice the height, same ratio
        l.resizeColumn(0, 500, 801);
        QCOMPARE(rect(l, "a").width(), 500);
        QCOMPARE(rect(l, "c").x(), 501);
        l.resizeColumn(0, 5000, 801);
        QCOMPARE(rect(l, "c").width(), PanelLayout::kMinWidth);
        // Never negative sizes in a tiny area.
        QVERIFY(rect(l, "a", 100, 40).height() >= 0);
    }

    void movesPanels()
    {
        PanelLayout l;
        for (const char *id : {"a", "b"})
            l.open(id);
        l.move("b", "a", "top");
        QCOMPARE(l.panels(), QStringList({"b", "a"}));
        l.move("b", "a", "right");
        QCOMPARE(l.columns(), 2);
        QCOMPARE(l.panels(), QStringList({"a", "b"}));
        l.move("a", "b", "bottom"); // its column is gone
        QCOMPARE(l.columns(), 1);
        QCOMPARE(l.panels(), QStringList({"b", "a"}));
        l.setMaxColumns(1); // no room beside: stacked on that side
        l.move("a", "b", "left");
        QCOMPARE(l.columns(), 1);
        QCOMPARE(l.panels(), QStringList({"a", "b"}));
        l.move("a", "a", "left");
        l.move("x", "a", "left");
        QCOMPARE(l.panels(), QStringList({"a", "b"}));
    }

    void savesAndRestores()
    {
        PanelLayout l;
        for (const char *id : {"a", "b", "c"})
            l.open(id);
        l.resizeRow("a", 200, 601);
        l.resizeColumn(0, 500, 801);
        PanelLayout m;
        m.restore(l.save());
        QCOMPARE(m.arrange(801, 601), l.arrange(801, 601));
        m.restore("not json");
        QVERIFY(m.panels().isEmpty());
        m.restore(R"([{"weight":-1,"panels":[{"id":"a","weight":0},{"id":"a"}]},{"panels":[]}])");
        QCOMPARE(m.panels(), QStringList({"a"}));
        QCOMPARE(rect(m, "a"), QRect(0, 0, 801, 601));
    }

    void savesMinimizedPanels()
    {
        PanelLayout l;
        for (const char *id : {"a", "b", "c"})
            l.open(id); // [a b] [c]
        l.minimize("b");
        PanelLayout m;
        m.restore(l.save());
        QCOMPARE(m.panels(), QStringList({"a", "c"}));
        QCOMPARE(m.minimized(), QStringList({"b"}));
        m.open("b"); // back below a, not in a new column
        QCOMPARE(m.columns(), 2);
        QCOMPARE(m.panels(), QStringList({"a", "b", "c"}));
        m.restore(R"({"columns":[],"minimized":{"x":{"column":-3}}})");
        QVERIFY(m.panels().isEmpty());
        QCOMPARE(m.minimized(), QStringList({"x"}));
        m.restore(QString()); // a session that never opened anything: nothing open
        QVERIFY(m.panels().isEmpty() && m.minimized().isEmpty());
    }

    void minimizedPanelComesBackWhereItWas()
    {
        PanelLayout l;
        for (const char *id : {"a", "b", "c", "d"})
            l.open(id); // [a b] [c d]
        l.resizeRow("c", 200, 601);
        l.resizeColumn(0, 300, 801);
        const QVariantMap before = l.arrange(801, 601);

        l.minimize("c");
        QCOMPARE(l.minimized(), QStringList({"c"}));
        QCOMPARE(l.panels(), QStringList({"a", "b", "d"}));
        l.open("c");
        QVERIFY(l.minimized().isEmpty());
        QCOMPARE(l.panels(), QStringList({"a", "b", "c", "d"}));
        QCOMPARE(l.arrange(801, 601), before);

        // Alone in its column: the column comes back at its place and width.
        l.close("d");
        const QVariantMap two = l.arrange(801, 601);
        l.minimize("a");
        l.minimize("b"); // the first column is gone
        QCOMPARE(l.columns(), 1);
        l.open("b");
        l.open("a");
        QCOMPARE(l.panels(), QStringList({"a", "b", "c"}));
        QCOMPARE(l.arrange(801, 601), two);

        // Closing for good forgets the place.
        l.minimize("c");
        l.close("c");
        QVERIFY(l.minimized().isEmpty());
    }

    void widenGivesTheWidthToOneColumn()
    {
        PanelLayout l;
        for (const char *id : {"files", "terminal", "browser"})
            l.open(id); // [files terminal] [browser]
        QCOMPARE(rect(l, "files").width(), 400);
        l.widen("files", 400, 801);
        QCOMPARE(rect(l, "files", 1201).width(), 800);
        QCOMPARE(rect(l, "browser", 1201).width(), 400);
        l.widen("files", -400, 1201);
        QCOMPARE(rect(l, "files").width(), 400);
        QCOMPARE(rect(l, "browser").width(), 400);
    }

    void busyPanels()
    {
        PanelLayout l;
        QSignalSpy spy(&l, &PanelLayout::busyChanged);
        l.setBusy("browser", true);
        l.setBusy("browser", true);
        QCOMPARE(l.busy(), QStringList({"browser"}));
        QCOMPARE(spy.count(), 1);
        l.setBusy("browser", false);
        QVERIFY(l.busy().isEmpty());
        QCOMPARE(spy.count(), 2);
    }
};

QTEST_GUILESS_MAIN(TestPanelLayout)
#include "test_panellayout.moc"
