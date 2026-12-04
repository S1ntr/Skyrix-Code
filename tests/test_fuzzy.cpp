#include <QtTest>

#include "core/FuzzyMatcher.h"

using skyrix::fuzzyScore;

class TestFuzzy : public QObject {
    Q_OBJECT
private slots:
    void emptyPatternMatches() { QCOMPARE(fuzzyScore("", "anything"), 0); }
    void nonSubsequenceFails()
    {
        QCOMPARE(fuzzyScore("xyz", "Toggle Sidebar"), -1);
        QCOMPARE(fuzzyScore("toolong", "tool"), -1);
    }
    void caseInsensitive() { QVERIFY(fuzzyScore("TS", "toggle sidebar") > 0); }
    void wordStartsBeatScattered()
    {
        // "ts" hits word starts in "Toggle Sidebar" but is scattered in "Settings".
        QVERIFY(fuzzyScore("ts", "Toggle Sidebar") > fuzzyScore("ts", "Settings"));
    }
    void prefixBeatsMiddle() { QVERIFY(fuzzyScore("term", "Terminal") > fuzzyScore("term", "Show Terminal Panel Extra")); }
    void spacesIgnored() { QVERIFY(fuzzyScore("show term", "Show Terminal") > 0); }
};

QTEST_APPLESS_MAIN(TestFuzzy)
#include "test_fuzzy.moc"
