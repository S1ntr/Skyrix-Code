#include <QtTest>

#include "core/ToolLabels.h"

using namespace skyrix;

class TestToolLabels : public QObject {
    Q_OBJECT

private slots:
    void nativeAndCliNamesShareLabels()
    {
        QCOMPARE(toolLabel("shell").done, QStringLiteral("Ran"));
        QCOMPARE(toolLabel("Bash").done, QStringLiteral("Ran"));
        QCOMPARE(toolLabel("Bash").live, QStringLiteral("Running"));
        QVERIFY(toolLabel("Bash").code);
        QCOMPARE(toolLabel("read_file").done, QStringLiteral("Read"));
        QCOMPARE(toolLabel("Read").done, QStringLiteral("Read"));
        QVERIFY(!toolLabel("Read").code);
        QCOMPARE(toolLabel("MultiEdit").done, QStringLiteral("Edited"));
        QCOMPARE(toolLabel("WebSearch").done, QStringLiteral("Searched the web"));
        QCOMPARE(toolLabel("web_search").live, QStringLiteral("Searching the web"));
        QCOMPARE(toolLabel("ToolSearch").done, QStringLiteral("Loaded tools"));
        QCOMPARE(toolLabel("mcp__github__create_issue").done, QStringLiteral("Called"));
    }

    void unknownToolKeepsItsName()
    {
        QCOMPARE(toolLabel("frobnicate").done, QStringLiteral("frobnicate"));
    }

    void sentenceTitlesHaveNoLabel()
    {
        // Their own title reads as a sentence ("Planned 3 steps").
        QVERIFY(toolLabel("todo").done.isEmpty());
        QVERIFY(toolLabel("skill").done.isEmpty());
        // Claude Code's Skill shows the skill's name after the label.
        QCOMPARE(toolLabel("Skill").done, QStringLiteral("Loaded skill"));
    }

    void cliTargets()
    {
        QCOMPARE(cliToolTarget("ToolSearch", {{"query", "select:WebSearch,WebFetch"}}),
                 QStringLiteral("WebSearch, WebFetch"));
        QCOMPARE(cliToolTarget("ToolSearch", {{"query", "notebook jupyter"}}),
                 QStringLiteral("notebook jupyter"));
        QCOMPARE(cliToolTarget("Bash", {{"command", "ctest  --preset dev"}}),
                 QStringLiteral("ctest --preset dev"));
        QCOMPARE(cliToolTarget("Read", {{"file_path", "C:/p/src/main.cpp"}}),
                 QStringLiteral("C:/p/src/main.cpp"));
        QCOMPARE(cliToolTarget("mcp__github__create_issue", {}),
                 QStringLiteral("github › create_issue"));
        QVERIFY(cliToolTarget("TodoWrite", {{"todos", QJsonArray{}}}).isEmpty());
        QCOMPARE(cliToolTarget("Task", {{"description", "Find the PTY code"}}),
                 QStringLiteral("Find the PTY code"));
    }
};

QTEST_GUILESS_MAIN(TestToolLabels)
#include "test_toollabels.moc"
