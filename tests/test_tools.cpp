#include <QJsonArray>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "FakeHttpServer.h"
#include "core/CheckpointStore.h"
#include "core/Database.h"
#include "core/PermissionService.h"
#include "core/TextDiff.h"
#include "tools/BackgroundProcesses.h"
#include "tools/FileTools.h"
#include "tools/ShellTool.h"
#include "tools/ToolRegistry.h"
#include "tools/WebTools.h"

using namespace skyrix;

class TestTools : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    ToolContext ctx() const { return {QDir::cleanPath(m_dir.path()), "s1"}; }
    void write(const QString &rel, const QByteArray &data)
    {
        const QString abs = m_dir.filePath(rel);
        QDir().mkpath(QFileInfo(abs).absolutePath());
        QFile f(abs);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    QByteArray read(const QString &rel)
    {
        QFile f(m_dir.filePath(rel));
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    }
    static ToolResult wait(ToolJob *job)
    {
        ToolResult out;
        bool done = false;
        QObject::connect(job, &ToolJob::finished, [&](const ToolResult &r) {
            out = r;
            done = true;
        });
        QTest::qWaitFor([&] { return done; }, 20000);
        return out;
    }

private slots:
    void init()
    {
        QDir(m_dir.path()).removeRecursively();
        QDir().mkpath(m_dir.path());
    }

    void readFile()
    {
        write("a.txt", "one\r\ntwo\nthree\n");
        ToolResult r = ReadFileTool::run({{"path", "a.txt"}}, ctx());
        QVERIFY(!r.isError);
        QVERIFY(r.content.startsWith("     1\tone\n     2\ttwo\n     3\tthree\n"));
        r = ReadFileTool::run({{"path", "a.txt"}, {"offset", 2}, {"limit", 1}}, ctx());
        QVERIFY(r.content.contains("     2\ttwo"));
        QVERIFY(r.content.contains("(lines 2–2 of 3)"));
        QVERIFY(ReadFileTool::run({{"path", "missing.txt"}}, ctx()).isError);
        write("bin.dat", QByteArray("ab\0cd", 5));
        QVERIFY(ReadFileTool::run({{"path", "bin.dat"}}, ctx()).isError);
    }

    void writeAndEdit()
    {
        ToolResult r = WriteFileTool::run({{"path", "sub/new.txt"}, {"content", "a\nb\n"}}, ctx());
        QVERIFY(!r.isError);
        QCOMPARE(read("sub/new.txt"), QByteArray("a\nb\n"));
        QCOMPARE(r.meta, QString("+2 −0"));

        r = EditFileTool::run({{"path", "sub/new.txt"}, {"old_string", "b"}, {"new_string", "c"}},
                              ctx());
        QVERIFY(!r.isError);
        QCOMPARE(read("sub/new.txt"), QByteArray("a\nc\n"));
        QCOMPARE(r.meta, QString("+1 −1"));

        write("dup.txt", "x\nx\n");
        r = EditFileTool::run({{"path", "dup.txt"}, {"old_string", "x"}, {"new_string", "y"}},
                              ctx());
        QVERIFY(r.isError); // ambiguous
        r = EditFileTool::run(
            {{"path", "dup.txt"}, {"old_string", "x"}, {"new_string", "y"}, {"replace_all", true}},
            ctx());
        QVERIFY(!r.isError);
        QCOMPARE(read("dup.txt"), QByteArray("y\ny\n"));
        QVERIFY(EditFileTool::run({{"path", "dup.txt"}, {"old_string", "zzz"}, {"new_string", "q"}},
                                  ctx())
                    .isError);

        // CRLF file edited with LF text keeps CRLF.
        write("crlf.txt", "a\r\nb\r\nc\r\n");
        r = EditFileTool::run(
            {{"path", "crlf.txt"}, {"old_string", "a\nb"}, {"new_string", "a\nB"}}, ctx());
        QVERIFY2(!r.isError, qPrintable(r.content));
        QCOMPARE(read("crlf.txt"), QByteArray("a\r\nB\r\nc\r\n"));

        EditFileTool edit;
        const QString preview =
            edit.preview({{"path", "crlf.txt"}, {"old_string", "B"}, {"new_string", "b2"}}, ctx());
        QVERIFY(preview.contains("- B"));
        QVERIFY(preview.contains("+ b2"));
    }

    void listGlobGrep()
    {
        write("src/main.cpp", "int main() { return 0; }\n");
        write("src/util/helper.h", "// TODO: helper\n");
        write("README.md", "todo list\n");
        write(".git/HEAD", "ref\n");
        write("node_modules/x/index.js", "TODO\n");

        ToolResult r = ListDirTool::run({}, ctx());
        QVERIFY(r.content.contains("src/"));
        QVERIFY(r.content.contains("README.md"));
        QVERIFY(!r.content.contains(".git"));

        QCOMPARE(QRegularExpression(GlobTool::globToRegex("**/*.{cpp,h}"))
                     .match("src/util/helper.h")
                     .hasMatch(),
                 true);
        QCOMPARE(QRegularExpression(GlobTool::globToRegex("src/*.cpp"))
                     .match("src/util/a.cpp")
                     .hasMatch(),
                 false);
        r = GlobTool::run({{"pattern", "**/*.{cpp,h}"}}, ctx());
        QVERIFY(r.content.contains("src/main.cpp"));
        QVERIFY(r.content.contains("src/util/helper.h"));
        QVERIFY(!r.content.contains("node_modules"));

        r = GrepTool::run({{"pattern", "todo"}, {"case_insensitive", true}}, ctx());
        QVERIFY(r.content.contains("README.md:1: todo list"));
        QVERIFY(r.content.contains("src/util/helper.h:1:"));
        QVERIFY(!r.content.contains("node_modules"));
        r = GrepTool::run({{"pattern", "todo"}, {"case_insensitive", true}, {"glob", "*.md"}},
                          ctx());
        QVERIFY(r.content.contains("README.md"));
        QVERIFY(!r.content.contains("helper.h"));
        QVERIFY(GrepTool::run({{"pattern", "("}}, ctx()).isError);
    }

    void shellRunsInProjectRoot()
    {
        write("marker.txt", "x");
        ShellTool shell;
#ifdef Q_OS_WIN
        const QString cmd = "Get-ChildItem -Name marker.txt; Write-Output 'žluťoučký'; exit 3";
#else
        const QString cmd = "ls marker.txt; echo 'žluťoučký'; exit 3";
#endif
        ToolJob *job = shell.start({{"command", cmd}}, ctx(), this);
        QByteArray live; // what it printed while running, as the transcript row shows it
        connect(job, &ToolJob::output, this, [&live](const QByteArray &chunk) { live += chunk; });
        const ToolResult r = wait(job);
        QVERIFY2(QString::fromUtf8(live).contains(QString::fromUtf8("žluťoučký")),
                 live.constData());
        QVERIFY2(r.content.contains("marker.txt"), qPrintable(r.content));
        QVERIFY2(r.content.contains(QString::fromUtf8("žluťoučký")), qPrintable(r.content));
        QVERIFY(r.isError);
        QCOMPARE(r.meta, QString("exit 3"));
    }

    void shellInTheBackground()
    {
        BackgroundProcesses bg;
        ShellTool shell(&bg);
        ShellOutputTool output(&bg);
        ShellKillTool killer(&bg);
        QVERIFY(shell.inputSchema()["properties"].toObject().contains("background"));
        QVERIFY(!ShellTool().inputSchema()["properties"].toObject().contains("background"));
#ifdef Q_OS_WIN
        const QString quick = "Write-Output 'ready'";
        const QString cmd = "Start-Sleep -Seconds 30";
#else
        const QString quick = "echo ready";
        const QString cmd = "sleep 30";
#endif
        // Returns at once with an id; the output waits for shell_output.
        ToolResult r = wait(shell.start({{"command", quick}, {"background", true}}, ctx(), this));
        QVERIFY2(!r.isError, qPrintable(r.content));
        QCOMPARE(r.meta, QString("background bg1"));
        QCOMPARE(bg.list("s1").size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!bg.list("s1")[0].running, 15000);
        r = wait(output.start({{"id", "bg1"}}, ctx(), this));
        QVERIFY2(r.content.contains("ready"), qPrintable(r.content));
        QVERIFY2(r.content.contains("exited with code 0"), qPrintable(r.content));
        r = wait(output.start({{"id", "bg1"}}, ctx(), this));
        QVERIFY2(!r.content.contains("ready"), qPrintable(r.content)); // already read
        // Someone watching it (the Info panel) sees all of it, from where they left off.
        qint64 at = 0;
        QVERIFY(QString::fromUtf8(bg.tail("bg1", "s1", &at)).contains("ready"));
        QVERIFY(at > 0);
        QVERIFY(bg.tail("bg1", "s1", &at).isEmpty());
        qint64 other = 0;
        QVERIFY(bg.tail("bg1", "s2", &other).isEmpty()); // another session's
        QVERIFY(bg.list("s1")[0].endedAt.isValid());

        // A dev server's "ready" arrives while it keeps running (native program output).
#ifdef Q_OS_WIN
        const QString chatty = "ping -n 30 127.0.0.1";
#else
        const QString chatty = "ping -c 30 -i 0.5 127.0.0.1";
#endif
        r = wait(shell.start({{"command", chatty}, {"background", true}}, ctx(), this));
        const QString chattyId = r.meta.section(' ', 1);
        QString seen;
        QTRY_VERIFY_WITH_TIMEOUT(
            (seen += bg.read(chattyId, "s1").value_or("")).contains("127.0.0.1"), 10000);
        QVERIFY2(bg.read(chattyId, "s1")->contains("still running"), qPrintable(seen));
        QVERIFY(bg.kill(chattyId, "s1"));

        // A long one: still running, waits when asked, stopped by shell_kill.
        r = wait(shell.start({{"command", cmd}, {"background", true}}, ctx(), this));
        QCOMPARE(r.meta, QString("background bg3"));
        r = wait(output.start({{"id", "bg3"}, {"wait_ms", 100}}, ctx(), this));
        QVERIFY2(r.content.contains("still running"), qPrintable(r.content));
        // Another session's process is not visible.
        QVERIFY(wait(output.start({{"id", "bg3"}}, {ctx().projectRoot, "s2"}, this)).isError);
        r = wait(killer.start({{"id", "bg3"}}, ctx(), this));
        QVERIFY(!r.isError);
        QVERIFY(!bg.list("s1")[2].running);
        QVERIFY(bg.list("s1")[2].stopped);
        QVERIFY(bg.read("bg3", "s1")->contains("[stopped]"));
        QVERIFY(wait(killer.start({{"id", "bg9"}}, ctx(), this)).isError);

        // A session's processes end with it.
        r = wait(shell.start({{"command", cmd}, {"background", true}}, ctx(), this));
        QCOMPARE(bg.list("s1").size(), 4);
        QCOMPARE(bg.list("s1").last().id, QString("bg4")); // in the order they started
        bg.killSession("s1");
        QVERIFY(bg.list("s1").isEmpty());
    }

    void shellQuoting()
    {
        ShellTool shell;
#ifdef Q_OS_WIN
        const QString cmd =
            "Write-Output \"a b\"; $x = \"q 'r'\"; Write-Output $x; Write-Output 'c\"d'";
#else
        const QString cmd = "echo \"a b\"; x=\"q 'r'\"; echo $x; echo 'c\"d'";
#endif
        const ToolResult r = wait(shell.start({{"command", cmd}}, ctx(), this));
        QVERIFY2(!r.isError, qPrintable(r.content));
        QVERIFY2(r.content.contains("a b"), qPrintable(r.content));
        QVERIFY2(r.content.contains("q 'r'"), qPrintable(r.content));
        QVERIFY2(r.content.contains("c\"d"), qPrintable(r.content));
    }

    void shellTimeout()
    {
        ShellTool shell;
#ifdef Q_OS_WIN
        const QString cmd = "Start-Sleep -Seconds 30";
#else
        const QString cmd = "sleep 30";
#endif
        const ToolResult r =
            wait(shell.start({{"command", cmd}, {"timeout_ms", 1000}}, ctx(), this));
        QVERIFY(r.isError);
        QCOMPARE(r.meta, QString("timeout"));
        QCOMPARE(ShellTool::truncateOutput(QString(100, 'a'), 20).size() < 100, true);

        // Processes started by the command die with it (marker file is never written).
        const QString marker = m_dir.filePath("late.txt");
#ifdef Q_OS_WIN
        const QString spawn =
            QString("Start-Process -NoNewWindow powershell -ArgumentList '-NoProfile','-Command',"
                    "'Start-Sleep 3; Set-Content -Path \"%1\" -Value x'; Start-Sleep 30")
                .arg(marker);
#else
        const QString spawn = QString("(sleep 3; echo x > '%1') & sleep 30").arg(marker);
#endif
        const ToolResult t =
            wait(shell.start({{"command", spawn}, {"timeout_ms", 1500}}, ctx(), this));
        QCOMPARE(t.meta, QString("timeout"));
        QTest::qWait(3500);
        QVERIFY2(!QFile::exists(marker), "child process survived the timeout");
    }

    // With somewhere to go on, a command is never cut off: at the time limit, or when the
    // user writes meanwhile, it runs on in the background and says how it ended.
    void commandRunsOnInTheBackground()
    {
        BackgroundProcesses bg;
        ShellTool shell(&bg);
        QSignalSpy ended(&bg, &BackgroundProcesses::movedEnded);
#ifdef Q_OS_WIN
        const QString cmd = "Write-Output first; Start-Sleep -Seconds 3; Write-Output last; exit 4";
#else
        const QString cmd = "echo first; sleep 3; echo last; exit 4";
#endif
        ToolResult r = wait(shell.start({{"command", cmd}, {"timeout_ms", 1500}}, ctx(), this));
        QVERIFY2(!r.isError, qPrintable(r.content));
        QCOMPARE(r.meta, QString("background bg1"));
        QVERIFY(bg.list("s1")[0].running);
        QVERIFY(bg.list("s1")[0].moved);
        QTRY_COMPARE_WITH_TIMEOUT(ended.size(), 1, 15000);
        QCOMPARE(ended[0][0].toString(), QString("bg1"));
        QCOMPARE(ended[0][1].toString(), QString("s1"));
        const QString out = bg.read("bg1", "s1").value_or(QString());
        QVERIFY2(out.contains("last"), qPrintable(out));
        QVERIFY2(out.contains("exited with code 4"), qPrintable(out));

        ToolJob *job = shell.start({{"command", cmd}}, ctx(), this);
        QTimer::singleShot(200, job, [job] { QVERIFY(job->moveToBackground()); });
        r = wait(job);
        QCOMPARE(r.meta, QString("background bg2"));
        QTRY_COMPARE_WITH_TIMEOUT(ended.size(), 2, 15000);
        // Nowhere to go on: refused, the caller keeps waiting.
        ShellTool alone;
        ToolJob *plain = alone.start({{"command", cmd}}, ctx(), this);
        QVERIFY(!plain->moveToBackground());
        plain->cancel();
        plain->deleteLater();
    }

    void textDiffHunks()
    {
        QString before;
        for (int i = 1; i <= 30; ++i)
            before += QString("line %1\r\n").arg(i);
        QString after = before;
        after.replace("line 3\r\n", "line three\r\n");
        after.replace("line 25\r\n", "");
        after += "tail\r\n";
        const QList<DiffHunk> h = diffHunks(before, after);
        QCOMPARE(h.size(), 2); // 3 is far from 25..30
        QCOMPARE(h[0].added, 1);
        QCOMPARE(h[0].removed, 1);
        QVERIFY(h[0].display.contains("- line 3"));
        QVERIFY(h[0].display.contains("+ line three"));
        QCOMPARE(h[1].removed, 1);
        QCOMPARE(h[1].added, 1);

        bool ok = false;
        QString partly = revertHunk(after, h[0], &ok);
        QVERIFY(ok);
        QVERIFY(partly.contains("line 3\r\n"));
        QVERIFY(!partly.contains("line three"));
        QVERIFY(partly.contains("tail")); // other hunk untouched
        // Reverting the second hunk on the partly reverted text: recompute first.
        const QList<DiffHunk> rest = diffHunks(before, partly);
        QCOMPARE(rest.size(), 1);
        QCOMPARE(revertHunk(partly, rest[0], &ok), before);
        QVERIFY(ok);
        // Stale hunk does not apply.
        revertHunk(before, h[0], &ok);
        QVERIFY(!ok);
        QVERIFY(diffHunks("same\n", "same\n").isEmpty());
        QCOMPARE(diffHunks("", "a\nb\n").first().added, 2);
    }

    void checkpoints()
    {
        Database db(m_dir.filePath("cp.db"), "cp-test");
        QVERIFY(db.isOpen());
        CheckpointStore cp(db.connectionName());
        write("a.txt", "v1");
        const QString a = m_dir.filePath("a.txt");
        const QString b = m_dir.filePath("new/b.txt");
        QVERIFY(cp.snapshot("s", 1, a));
        write("a.txt", "v2");
        QVERIFY(cp.snapshot("s", 1, a)); // ignored: turn 1 already has a.txt
        QVERIFY(cp.snapshot("s", 1, b)); // did not exist
        write("new/b.txt", "created");
        QCOMPARE(cp.turn("s", 1).size(), 2);
        QCOMPARE(cp.turn("s", 1)[0].content, QByteArray("v1"));

        QVERIFY(cp.snapshot("s", 5, a)); // later turn sees v2
        write("a.txt", "v3");
        QCOMPARE(cp.turnsWithChanges("s"), QList<int>({1, 5}));

        QVERIFY(cp.restoreFile("s", 5, a));
        QCOMPARE(read("a.txt"), QByteArray("v2"));

        const QStringList restored = cp.rewind("s", 1);
        QCOMPARE(restored.size(), 2);
        QCOMPARE(read("a.txt"), QByteArray("v1"));
        QVERIFY(!QFile::exists(b)); // created in the turn → removed
        QVERIFY(cp.turnsWithChanges("s").isEmpty());
    }

    void webFetch()
    {
        FakeHttpServer server;
        server.enqueue({200,
                        {{"Content-Type", "text/html; charset=utf-8"}},
                        "<html><head><title>x</title><style>p{}</style></head><body><h1>Title</h1>"
                        "<script>alert(1)</script><p>Hello <b>world</b> &amp; more.</p>"
                        "<ul><li>one</li><li>two</li></ul></body></html>"});
        server.enqueue({404, {}, "nope"});
        WebFetchTool fetch;
        ToolResult r = wait(fetch.start({{"url", server.baseUrl() + "/page"}}, ctx(), this));
        QVERIFY2(!r.isError, qPrintable(r.content));
        QVERIFY(r.content.contains("# Title"));
        // Bold comes out as **world** only with real fonts (not on the offscreen platform).
        QVERIFY2(r.content.contains("**world** & more.") || r.content.contains("world & more."),
                 qPrintable(r.content));
        QVERIFY(r.content.contains("- one"));
        QVERIFY(!r.content.contains("alert"));
        r = wait(fetch.start({{"url", server.baseUrl() + "/missing"}}, ctx(), this));
        QVERIFY(r.isError);
        QVERIFY(r.content.contains("404"));
        QVERIFY(wait(fetch.start({{"url", "file:///etc/passwd"}}, ctx(), this)).isError);
    }

    void webSearch()
    {
        QFile f(QFINDTESTDATA("fixtures/duckduckgo.html"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray html = f.readAll();
        const QList<SearchHit> hits = WebSearchTool::parseDuckDuckGo(html);
        QCOMPARE(hits.size(), 2); // ad skipped
        QCOMPARE(hits[0].title, QString("QML Introduction | Qt 6"));
        QCOMPARE(hits[0].url, QString("https://doc.qt.io/qt-6/qml-intro.html"));
        QCOMPARE(hits[0].snippet, QString("An introduction to QML & Qt Quick."));
        QCOMPARE(hits[1].url, QString("https://example.com/direct"));

        // Connected SearXNG fails → falls back to DuckDuckGo.
        FakeHttpServer server;
        server.enqueue({500, {}, "{}"});
        server.enqueue({200, {{"Content-Type", "text/html"}}, html});
        WebSearchTool search;
        search.setDuckDuckGoUrl(server.baseUrl() + "/html/");
        search.setEndpointSource(
            [&] { return QList<SearchEndpoint>{{"searxng", server.baseUrl(), {}}}; });
        const ToolResult r = wait(search.start({{"query", "qml intro"}}, ctx(), this));
        QVERIFY2(!r.isError, qPrintable(r.content));
        QVERIFY(r.content.contains("duckduckgo"));
        QVERIFY(r.content.contains("https://doc.qt.io/qt-6/qml-intro.html"));
        QCOMPARE(server.requests().size(), 2);
        QVERIFY(server.requests()[0].path.startsWith("/search?q=qml%20intro&format=json"));
        QVERIFY(server.requests()[1].path.startsWith("/html/?q=qml%20intro"));

        const QByteArray brave =
            R"({"web":{"results":[{"title":"A","url":"https://a","description":"d"}]}})";
        QCOMPARE(WebSearchTool::parseJson("brave", brave).first().snippet, QString("d"));
        const QByteArray serper = R"({"organic":[{"title":"S","link":"https://s","snippet":"x"}]})";
        QCOMPARE(WebSearchTool::parseJson("serper", serper).first().url, QString("https://s"));
    }

    void webPermissions()
    {
        auto reg = ToolRegistry::createDefault();
        PermissionService p;
        using D = PermissionService::Decision;
        ITool *fetch = reg->find("web_fetch");
        ITool *search = reg->find("web_search");
        const QJsonObject page{{"url", "https://docs.example.com/a"}};
        QCOMPARE(p.decide("s", *search, {{"query", "x"}}, ctx(), "ask"), D::Allow);
        QCOMPARE(p.decide("s", *fetch, page, ctx(), "ask"), D::Ask);
        QCOMPARE(p.decide("s", *fetch, page, ctx(), "plan"), D::Allow);
        QCOMPARE(p.decide("s", *fetch, page, ctx(), "auto"), D::Allow);
        p.allowForSession("s", *fetch, page);
        QCOMPARE(
            p.decide("s", *fetch, QJsonObject{{"url", "https://docs.example.com/b"}}, ctx(), "ask"),
            D::Allow);
        QCOMPARE(
            p.decide("s", *fetch, QJsonObject{{"url", "https://other.example.com/"}}, ctx(), "ask"),
            D::Ask);
    }

    void permissionRules()
    {
        auto reg = ToolRegistry::createDefault();
        PermissionService p;
        using D = PermissionService::Decision;
        ITool *edit = reg->find("edit_file");
        ITool *shell = reg->find("shell");
        ITool *fetch = reg->find("web_fetch");
        const QJsonArray json{
            QJsonObject{{"action", "deny"}, {"tool", "shell"}, {"pattern", "rm -rf*"}},
            QJsonObject{{"action", "allow"}, {"tool", "shell"}, {"pattern", "npm test*"}},
            QJsonObject{{"action", "allow"}, {"tool", "edit"}, {"pattern", "src/*"}},
            QJsonObject{{"action", "deny"}, {"tool", "web"}, {"pattern", "*.tracker.io"}},
            QJsonObject{{"action", "maybe"}, {"tool", "shell"}}}; // not a rule
        p.setRules(PermissionService::rulesFromJson(json));
        QCOMPARE(p.rules().size(), 4);
        QCOMPARE(PermissionService::rulesFromJson(PermissionService::rulesToJson(p.rules())),
                 p.rules());

        // Deny wins in every mode, Full auto included.
        QCOMPARE(p.decide("s", *shell, {{"command", "rm -rf build"}}, ctx(), "full"), D::Deny);
        QCOMPARE(p.decide("s", *fetch, {{"url", "https://a.tracker.io/x"}}, ctx(), "auto"),
                 D::Deny);
        // Allow runs it without asking (the pattern spans the whole command).
        QCOMPARE(p.decide("s", *shell, {{"command", "npm test -- --watch"}}, ctx(), "ask"),
                 D::Allow);
        QCOMPARE(p.decide("s", *shell, {{"command", "npm install"}}, ctx(), "ask"), D::Ask);
        // Files: every path of the call, relative to the project root.
        QCOMPARE(p.decide("s", *edit, {{"path", "src/a/b.cpp"}}, ctx(), "ask"), D::Allow);
        QCOMPARE(p.decide("s", *edit, {{"path", "docs/a.md"}}, ctx(), "ask"), D::Ask);
        // Plan mode still changes nothing.
        QCOMPARE(p.decide("s", *edit, {{"path", "src/a.cpp"}}, ctx(), "plan"), D::Deny);
        QVERIFY(p.matchingRule("deny", *shell, {{"command", "RM -RF /"}}, ctx())); // any case
    }

    void permissions()
    {
        auto reg = ToolRegistry::createDefault();
        PermissionService p;
        using D = PermissionService::Decision;
        ITool *read = reg->find("read_file");
        ITool *edit = reg->find("edit_file");
        ITool *shell = reg->find("shell");
        const QJsonObject inside{{"path", "a.txt"}};
        const QJsonObject outside{{"path", QDir::cleanPath(m_dir.path() + "/../elsewhere.txt")}};
        const QJsonObject cmd{{"command", "git status"}};

        QCOMPARE(p.decide("s", *read, inside, ctx(), "ask"), D::Allow);
        QCOMPARE(p.decide("s", *edit, inside, ctx(), "ask"), D::Ask);
        QCOMPARE(p.decide("s", *shell, cmd, ctx(), "ask"), D::Ask);
        QCOMPARE(p.decide("s", *edit, inside, ctx(), "auto"), D::Allow);
        QCOMPARE(p.decide("s", *shell, cmd, ctx(), "auto"), D::Ask);
        QCOMPARE(p.decide("s", *edit, inside, ctx(), "plan"), D::Deny);
        QCOMPARE(p.decide("s", *read, inside, ctx(), "plan"), D::Allow);
        QCOMPARE(p.decide("s", *shell, cmd, ctx(), "full"), D::Allow);
        // Outside the project: always asked, except full auto.
        QCOMPARE(p.decide("s", *read, outside, ctx(), "ask"), D::Ask);
        QCOMPARE(p.decide("s", *edit, outside, ctx(), "auto"), D::Ask);
        QCOMPARE(p.decide("s", *edit, outside, ctx(), "full"), D::Allow);

        // Session rules: shell per exact command, edits per tool; other sessions unaffected.
        p.allowForSession("s", *shell, cmd);
        QCOMPARE(p.decide("s", *shell, cmd, ctx(), "ask"), D::Allow);
        QCOMPARE(p.decide("s", *shell, QJsonObject{{"command", "rm -rf x"}}, ctx(), "ask"), D::Ask);
        QCOMPARE(p.decide("other", *shell, cmd, ctx(), "ask"), D::Ask);
        p.allowForSession("s", *edit, inside);
        QCOMPARE(p.decide("s", *edit, QJsonObject{{"path", "b.txt"}}, ctx(), "ask"), D::Allow);
        QCOMPARE(p.decide("s", *edit, outside, ctx(), "ask"), D::Ask); // still asked outside

        QCOMPARE(reg->specs(true).size(),
                 7); // + web_search, web_fetch // plan mode: read tools only
        QCOMPARE(reg->specs(false).size(), 12); // + multi_edit, notebook_edit
    }
};

QTEST_MAIN(TestTools)
#include "test_tools.moc"
