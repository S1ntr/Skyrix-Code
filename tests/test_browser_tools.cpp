#include <QSignalSpy>
#include <QtTest>

#include "core/BrowserBridge.h"
#include "tools/BrowserTools.h"

using namespace skyrix;

namespace {

// Answers like the panel would, after a turn of the event loop.
class FakeBrowser : public IBrowser {
public:
    bool up = true;
    QList<QPair<QString, QJsonObject>> requests;
    BrowserReply next{true, QStringLiteral("ok"), {}};
    bool available() const override { return up; }
    void request(const QString &action, const QJsonObject &args,
                 std::function<void(const BrowserReply &)> done) override
    {
        requests.append({action, args});
        const BrowserReply r = next;
        QTimer::singleShot(0, [done, r] { done(r); });
    }
};

ToolResult run(ITool &tool, const QJsonObject &input)
{
    QObject owner;
    ToolResult out;
    bool done = false;
    ToolJob *job = tool.start(input, {}, &owner);
    QObject::connect(job, &ToolJob::finished, [&](const ToolResult &r) {
        out = r;
        done = true;
    });
    if (!QTest::qWaitFor([&] { return done; }, 3000))
        out = {QStringLiteral("timeout"), true, {}};
    return out;
}

ITool *find(std::vector<std::unique_ptr<ITool>> &tools, const QString &name)
{
    for (auto &t : tools)
        if (t->name() == name)
            return t.get();
    return nullptr;
}

} // namespace

class TestBrowserTools : public QObject {
    Q_OBJECT

private slots:
    void toolsMapToRequests()
    {
        FakeBrowser fake;
        auto tools = BrowserTool::all([&fake]() -> IBrowser * { return &fake; });
        QCOMPARE(tools.size(), size_t(18));
        QVERIFY(find(tools, "browser_open")->available());
        fake.up = false; // the panel is gone: not offered to the model
        QVERIFY(!find(tools, "browser_snapshot")->available());
        fake.up = true;

        fake.next = {true, QStringLiteral("Opened “Landing” (http://localhost:5173/)"), {}};
        ToolResult r = run(*find(tools, "browser_open"), {{"url", "localhost:5173"}});
        QVERIFY(!r.isError);
        QVERIFY(r.content.contains("Landing"));
        QCOMPARE(fake.requests.last().first, QStringLiteral("open"));
        QCOMPARE(fake.requests.last().second["url"].toString(),
                 QStringLiteral("http://localhost:5173")); // scheme added

        run(*find(tools, "browser_snapshot"), {});
        QCOMPARE(fake.requests.last().first, QStringLiteral("snapshot"));

        // Window size: a preset becomes its size; storage changes are checked first.
        run(*find(tools, "browser_viewport"), {{"preset", "mobile"}});
        QCOMPARE(fake.requests.last().first, QStringLiteral("viewport"));
        QCOMPARE(fake.requests.last().second["width"].toInt(), 390);
        QCOMPARE(fake.requests.last().second["height"].toInt(), 844);
        const qsizetype before = fake.requests.size();
        QVERIFY(
            run(*find(tools, "browser_storage_set"), {{"area", "local"}, {"op", "drop"}}).isError);
        QVERIFY(
            run(*find(tools, "browser_storage_set"), {{"area", "local"}, {"op", "set"}}).isError);
        QCOMPARE(fake.requests.size(), before); // refused before reaching the page
        QCOMPARE(find(tools, "browser_storage")->kind(), ToolKind::Read);
        QCOMPARE(find(tools, "browser_storage_set")->kind(), ToolKind::Execute);

        run(*find(tools, "browser_click"), {{"ref", 3}});
        QCOMPARE(fake.requests.last().second["ref"].toInt(), 3);

        run(*find(tools, "browser_type"), {{"ref", "e7"}, {"text", "a@b.c"}, {"submit", true}});
        QCOMPARE(fake.requests.last().first, QStringLiteral("type"));
        QCOMPARE(fake.requests.last().second["ref"].toInt(), 7);
        QCOMPARE(fake.requests.last().second["text"].toString(), QStringLiteral("a@b.c"));
        QVERIFY(fake.requests.last().second["submit"].toBool());

        run(*find(tools, "browser_eval"), {{"script", "document.title"}});
        QCOMPARE(fake.requests.last().second["script"].toString(),
                 QStringLiteral("document.title"));

        // A failure in the page reaches the model as an error.
        fake.next = {false, {}, QStringLiteral("Stale ref 3: take a new snapshot.")};
        r = run(*find(tools, "browser_click"), {{"ref", 3}});
        QVERIFY(r.isError);
        QVERIFY(r.content.contains("Stale ref"));
    }

    void invalidInputNeverReachesTheBrowser()
    {
        FakeBrowser fake;
        auto tools = BrowserTool::all([&fake]() -> IBrowser * { return &fake; });
        QVERIFY(run(*find(tools, "browser_open"), {}).isError);
        // Web pages only: no local files or scripts through the browser.
        for (const char *url :
             {"file:///C:/Users/x/.ssh/id_rsa", "javascript:alert(1)",
              "view-source:http://localhost/", "chrome://settings", "FILE:///etc/passwd"}) {
            const ToolResult r = run(*find(tools, "browser_open"), {{"url", url}});
            QVERIFY2(r.isError, url);
            QVERIFY(r.content.contains("Only http and https"));
        }
        QVERIFY(run(*find(tools, "browser_click"), {}).isError);
        QVERIFY(run(*find(tools, "browser_type"), {{"text", "x"}}).isError);
        QVERIFY(run(*find(tools, "browser_eval"), {{"script", "  "}}).isError);
        QVERIFY(fake.requests.isEmpty());
    }

    void permissionKinds()
    {
        auto tools = BrowserTool::all([]() -> IBrowser * { return nullptr; });
        QCOMPARE(find(tools, "browser_open")->kind(), ToolKind::Network);
        QCOMPARE(find(tools, "browser_snapshot")->kind(), ToolKind::Read);
        QCOMPARE(find(tools, "browser_click")->kind(), ToolKind::Execute);
        QCOMPARE(find(tools, "browser_type")->kind(), ToolKind::Execute);
        QCOMPARE(find(tools, "browser_eval")->kind(), ToolKind::Execute);
        // No browser at all: a clear error, not a hang.
        const ToolResult r = run(*find(tools, "browser_snapshot"), {});
        QVERIFY(r.isError);
        QVERIFY(r.content.contains("not available"));
    }

    void bridgeRoundTrip()
    {
        BrowserBridge bridge;
        bridge.activeLingerMs = 50;
        BrowserReply got;
        bool done = false;
        // Not attached: fails at once.
        bridge.request("snapshot", {}, [&](const BrowserReply &r) {
            got = r;
            done = true;
        });
        QVERIFY(done && !got.ok);

        bridge.setAttached(true);
        QSignalSpy requested(&bridge, &BrowserBridge::requested);
        QSignalSpy active(&bridge, &BrowserBridge::activeChanged);
        done = false;
        bridge.request("click", {{"ref", 2}}, [&](const BrowserReply &r) {
            got = r;
            done = true;
        });
        QCOMPARE(requested.size(), 1);
        QVERIFY(bridge.active());
        const int id = requested[0][0].toInt();
        QCOMPARE(requested[0][1].toString(), QStringLiteral("click"));
        QCOMPARE(requested[0][2].toMap()["ref"].toInt(), 2);
        bridge.reply(id, true, "clicked");
        QVERIFY(done && got.ok);
        QCOMPARE(got.text, QStringLiteral("clicked"));
        bridge.reply(id, false, "late"); // answered already: ignored
        QCOMPARE(got.text, QStringLiteral("clicked"));
        QTRY_VERIFY(!bridge.active()); // lingers a moment, then off

        // Unanswered: times out.
        bridge.timeoutMs = 50;
        done = false;
        bridge.request("open", {{"url", "http://x"}}, [&](const BrowserReply &r) {
            got = r;
            done = true;
        });
        QTRY_VERIFY(done);
        QVERIFY(!got.ok);
        QVERIFY(got.error.contains("in time"));

        // Panel gone while a request waits: it fails.
        bridge.timeoutMs = 5000;
        done = false;
        bridge.request("snapshot", {}, [&](const BrowserReply &r) {
            got = r;
            done = true;
        });
        bridge.setAttached(false);
        QVERIFY(done && !got.ok);
    }

    void closedBrowserOpensForTheAgent()
    {
        // The user closed the panel: the agent's request opens it and goes once it is up.
        BrowserBridge bridge;
        bridge.setOpenable(true);
        QVERIFY(bridge.available()); // the tools stay offered
        QSignalSpy open(&bridge, &BrowserBridge::openRequested);
        QSignalSpy requested(&bridge, &BrowserBridge::requested);
        BrowserReply got;
        int answers = 0;
        auto done = [&](const BrowserReply &r) {
            got = r;
            ++answers;
        };
        bridge.request("open", {{"url", "http://x"}}, done);
        bridge.request("snapshot", {}, done);
        QCOMPARE(open.size(), 1); // one opening for both
        QCOMPARE(answers, 0);
        QCOMPARE(requested.size(), 0);
        bridge.setAttached(true); // the panel came up
        QCOMPARE(requested.size(), 2);
        QCOMPARE(requested[0][1].toString(), QStringLiteral("open"));
        bridge.reply(requested[0][0].toInt(), true, "opened");
        bridge.reply(requested[1][0].toInt(), true, "page");
        QCOMPARE(answers, 2);
        QVERIFY(got.ok);

        // It never comes up: the waiting request fails instead of hanging.
        bridge.setAttached(false);
        bridge.openTimeoutMs = 50;
        answers = 0;
        bridge.request("snapshot", {}, done);
        QTRY_COMPARE(answers, 1);
        QVERIFY(!got.ok);
        QVERIFY(got.error.contains("did not open"));
    }
};

QTEST_GUILESS_MAIN(TestBrowserTools)
#include "test_browser_tools.moc"
