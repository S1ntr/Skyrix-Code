#include <QtTest>

#include "app/TranscriptModel.h"
#include "core/ToolLabels.h"

#include <QDir>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTranslator>

using namespace skyrix;

class TestToolLabels : public QObject {
    Q_OBJECT
    QTranslator m_plurals;

private slots:
    void initTestCase()
    {
        // As the app does: English plural forms ("edited 1 file" / "edited %n files").
        QVERIFY(m_plurals.load(QStringLiteral(":/i18n/skyrix_en")));
        QCoreApplication::installTranslator(&m_plurals);
    }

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
                 QStringLiteral("Web search, Web fetch"));
        // Skyrix's own tools by their names, not the bridge's ids.
        QCOMPARE(cliToolTarget("ToolSearch",
                               {{"query", "select:mcp__skyrix__session_title,mcp__skyrix__todo,"
                                          "mcp__skyrix__agent,WebSearch"}}),
                 QStringLiteral("Skyrix Title, Skyrix To-do, Skyrix Agent, Web search"));
        QCOMPARE(toolDisplayName("mcp__skyrix__browser_click"),
                 QStringLiteral("Skyrix Browser click"));
        QCOMPARE(toolDisplayName("mcp__github__create_issue"),
                 QStringLiteral("github › create issue"));
        QCOMPARE(toolDisplayName("NotebookEdit"), QStringLiteral("Notebook edit"));
        QCOMPARE(toolDisplayName("TaskStop"), QStringLiteral("Task stop"));
        QCOMPARE(cliToolTarget("ToolSearch", {{"query", "notebook jupyter"}}),
                 QStringLiteral("notebook jupyter"));
        QCOMPARE(cliToolTarget("Bash", {{"command", "ctest  --preset dev"}}),
                 QStringLiteral("ctest --preset dev"));
        QCOMPARE(cliToolTarget("Read", {{"file_path", "C:/p/src/main.cpp"}}),
                 QStringLiteral("C:/p/src/main.cpp"));
        // Inside the project: relative to it; outside: the whole path.
        const QString root = QDir::rootPath() + QStringLiteral("p");
        QCOMPARE(cliToolTarget("Edit", {{"file_path", root + "/src/ui/Main.qml"}}, root),
                 QStringLiteral("src/ui/Main.qml"));
        QCOMPARE(cliToolTarget("Read", {{"file_path", QDir::rootPath() + "q/a.cpp"}}, root),
                 QDir::rootPath() + QStringLiteral("q/a.cpp"));
        QCOMPARE(cliToolTarget("Bash", {{"command", root + "/x"}}, root), root + "/x");
#ifdef Q_OS_WIN
        QCOMPARE(cliToolTarget("Edit", {{"file_path", "C:\\P\\src\\a.cpp"}}, "C:/p"),
                 QStringLiteral("src/a.cpp"));
#endif
        QCOMPARE(cliToolTarget("mcp__github__create_issue", {}),
                 QStringLiteral("github › create issue"));
        QVERIFY(cliToolTarget("TodoWrite", {{"todos", QJsonArray{}}}).isEmpty());
        QCOMPARE(cliToolTarget("Task", {{"description", "Find the PTY code"}}),
                 QStringLiteral("Find the PTY code"));
    }

    void titlesAreOneLine()
    {
        QCOMPARE(oneLineTitle(QStringLiteral("D=x; mkdir -p \"$D\"; echo \"\ntest ok\n$D\"")),
                 QStringLiteral("D=x; mkdir -p \"$D\"; echo \" test ok $D\""));
        QCOMPARE(oneLineTitle(QStringLiteral("  a\r\n\tb  ")), QStringLiteral("a b"));
        QCOMPARE(oneLineTitle(QString()), QString());
        const QString cut = oneLineTitle(QString(500, QLatin1Char('x')), 10);
        QCOMPARE(cut.size(), 10);
        QVERIFY(cut.endsWith(QChar(0x2026)));
        QVERIFY(!oneLineTitle(QStringLiteral("cat <<EOF\nline\nEOF")).contains(QLatin1Char('\n')));
    }

    void cliEditsCountLines()
    {
        QCOMPARE(cliEditMeta("Edit", {{"old_string", "a\nb\nc\n"}, {"new_string", "a\nB\nc\nd\n"}}),
                 QStringLiteral("+2 −1"));
        QCOMPARE(cliEditMeta("Write", {{"content", "x\ny\n"}}), QStringLiteral("+2 −0"));
        QVERIFY(cliEditMeta("Bash", {{"command", "ls"}}).isEmpty());
        int a = 0, r = 0;
        QVERIFY(parseDiffMeta(QStringLiteral("+12 −3"), &a, &r));
        QCOMPARE(a, 12);
        QCOMPARE(r, 3);
        QVERIFY(!parseDiffMeta(QStringLiteral("184 lines"), &a, &r));
    }

    void summaryCountsWork()
    {
        const WorkSummary s = summarizeWork({
            {"", "", "", false},
            {"read_file", "a.cpp", "10 lines", false},
            {"Read", "a.cpp", "", false},
            {"read_file", "b.cpp", "", false},
            {"shell", "ctest", "exit 1", true},
            {"Bash", "git status", "", false},
            {"edit_file", "a.cpp", "+12 −3", false},
            {"Edit", "a.cpp", "+1 −1", false},
            {"ToolSearch", "WebSearch", "", false},
        });
        QCOMPARE(s.text, QStringLiteral("Edited 1 file, ran 2 commands, read 2 files"));
        QCOMPARE(s.added, 13);
        QCOMPARE(s.removed, 4);
        QCOMPARE(s.failed, 1);
        QCOMPARE(summarizeWork({{"WebSearch", "q", "", false}}).text,
                 QStringLiteral("Searched the web"));
    }

    // Antigravity wraps an MCP call: {"ServerName", "ToolName", "Arguments"}.
    void wrappedMcpCallUnwraps()
    {
        QString name = "browser_click";
        QJsonObject input{{"ServerName", "skyrix"},
                          {"ToolName", "browser_click"},
                          {"Arguments", QJsonObject{{"ref", 35}}}};
        QVERIFY(unwrapMcpCall(&name, &input));
        QCOMPARE(name, QStringLiteral("mcp__skyrix__browser_click"));
        QCOMPARE(input, QJsonObject({{"ref", 35}}));
        // No arguments at all (browser_snapshot): an empty input.
        name = "browser_snapshot";
        input = {{"ServerName", "skyrix"}, {"ToolName", "browser_snapshot"}};
        QVERIFY(unwrapMcpCall(&name, &input));
        QVERIFY(input.isEmpty());
        // Anything else stays as it is.
        name = "shell";
        input = {{"command", "ls"}, {"ToolName", "x"}};
        QVERIFY(!unwrapMcpCall(&name, &input));
        QCOMPARE(name, QStringLiteral("shell"));
        QCOMPARE(input.value("command").toString(), QStringLiteral("ls"));
        // Skyrix's own tools called over the bridge count as what they are.
        QCOMPARE(summarizeWork({{"mcp__skyrix__browser_click", "", "", false},
                                {"mcp__skyrix__todo", "", "", false}})
                     .text,
                 QStringLiteral("Used the browser"));
    }

    void writeOverAFileIsAnEdit()
    {
        // Claude Code's and Skyrix's results for a new file and for one that was there.
        QVERIFY(!writeReplacedFile("Write", "File created successfully at: C:/p/a.cpp"));
        QVERIFY(writeReplacedFile("Write", "The file C:/p/a.cpp has been updated successfully."));
        QVERIFY(writeReplacedFile("write_file", "Updated src/a.cpp."));
        QVERIFY(!writeReplacedFile("write_file", "Created src/a.cpp."));
        QVERIFY(!writeReplacedFile("Edit", "The file a.cpp has been updated successfully."));
        QCOMPARE(doneLabel("Write", "The file a.cpp has been updated successfully."),
                 toolLabel("Edit").done);
        QCOMPARE(doneLabel("Write", "File created successfully at: a.cpp"),
                 toolLabel("Write").done);

        // The run's summary: a rewrite counts as an edit; a file made and then edited, as written.
        WorkStep rewrite{"Write", "a.cpp", "+3 −0", false};
        rewrite.replaced = true;
        QCOMPARE(summarizeWork({rewrite, {"Bash", "make", "", false}, {"Bash", "ctest", "", false}})
                     .text,
                 QStringLiteral("Edited 1 file, ran 2 commands"));
        QCOMPARE(summarizeWork({{"Write", "new.cpp", "+9 −0", false},
                                {"Edit", "new.cpp", "+1 −1", false},
                                {"Edit", "old.cpp", "+1 −1", false}})
                     .text,
                 QStringLiteral("Edited 1 file, wrote 1 file"));
        QCOMPARE(summarizeWork({{"apply_patch", "a.cpp", "+1 −1", false}}).text,
                 QStringLiteral("Edited 1 file"));
    }

    void runFoldsOnceAMessageFollows()
    {
        TranscriptModel m;
        auto tool = [](const char *name, const char *meta) {
            TranscriptModel::Item i{QStringLiteral("tool")};
            i.tool = QString::fromLatin1(name);
            i.title = QStringLiteral("x");
            i.meta = QString::fromUtf8(meta);
            return i;
        };
        auto role = [&m](int row, int r) { return m.data(m.index(row), r); };
        m.append({QStringLiteral("user"), QStringLiteral("go")});
        m.append(tool("read_file", ""));
        m.append(tool("edit_file", "+3 \xe2\x88\x92"
                                   "1"));
        // Still working: nothing folds.
        QVERIFY(!role(1, TranscriptModel::GroupFirstRole).toBool());
        QVERIFY(!role(2, TranscriptModel::GroupHiddenRole).toBool());
        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);
        m.append({QStringLiteral("assistant"), QStringLiteral("Done.")});
        QVERIFY(!changed.isEmpty());
        QVERIFY(role(1, TranscriptModel::GroupFirstRole).toBool());
        QVERIFY(!role(1, TranscriptModel::GroupHiddenRole).toBool());
        QVERIFY(role(2, TranscriptModel::GroupHiddenRole).toBool());
        QCOMPARE(role(1, TranscriptModel::SummaryRole).toString(),
                 QStringLiteral("Edited 1 file, read 1 file"));
        QCOMPARE(role(1, TranscriptModel::AddedRole).toInt(), 3);
        QCOMPARE(role(1, TranscriptModel::RemovedRole).toInt(), 1);
        m.toggleGroup(2);
        QVERIFY(role(1, TranscriptModel::GroupOpenRole).toBool());
        QVERIFY(!role(2, TranscriptModel::GroupHiddenRole).toBool());
        m.toggleGroup(1);
        QVERIFY(role(2, TranscriptModel::GroupHiddenRole).toBool());
        // A single call stays as it is.
        m.append(tool("shell", "exit 0"));
        m.append({QStringLiteral("assistant"), QStringLiteral("Ok.")});
        QVERIFY(!role(4, TranscriptModel::GroupFirstRole).toBool());
        // A background task that ended folds with the work around it instead of splitting it.
        TranscriptModel::Item task{QStringLiteral("notice")};
        task.icon = QStringLiteral("background");
        task.title = QStringLiteral("Background task failed");
        task.failed = true;
        m.append(tool("read_file", "")); // 6
        m.append(task);                  // 7
        m.append(tool("shell", "exit 0"));
        m.append({QStringLiteral("assistant"), QStringLiteral("Built.")});
        QVERIFY(role(6, TranscriptModel::GroupFirstRole).toBool());
        QVERIFY(role(7, TranscriptModel::GroupHiddenRole).toBool());
        QVERIFY(role(8, TranscriptModel::GroupHiddenRole).toBool());
        QCOMPARE(role(6, TranscriptModel::SummaryRole).toString(),
                 QStringLiteral("Ran 1 command, read 1 file"));
        QCOMPARE(role(6, TranscriptModel::GroupFailedRole).toInt(), 1); // the failed task
        // Other notices still stand on their own.
        m.append({QStringLiteral("notice"), QStringLiteral("Model switched")});
        QVERIFY(!role(10, TranscriptModel::JoinPrevRole).toBool());
    }
};

QTEST_GUILESS_MAIN(TestToolLabels)
#include "test_toollabels.moc"
