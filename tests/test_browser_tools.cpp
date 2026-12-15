#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "core/BrowserBridge.h"
#include "core/CookieJournal.h"
#include "tools/BrowserTools.h"

using namespace skyrix;

namespace {

// Answers like the panel would, after a turn of the event loop.
class FakeBrowser : public IBrowser {
public:
    bool up = true;
    QList<QPair<QString, QJsonObject>> requests;
    QStringList sessions;
    BrowserReply next{true, QStringLiteral("ok"), {}};
    bool available() const override { return up; }
    void request(const QString &session, const QString &action, const QJsonObject &args,
                 std::function<void(const BrowserReply &)> done) override
    {
        sessions.append(session);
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
        QVERIFY(run(*find(tools, "browser_type"), {{"ref", 2}}).isError); // no text
        QVERIFY(run(*find(tools, "browser_eval"), {{"script", "  "}}).isError);
        QVERIFY(run(*find(tools, "browser_navigate"), {{"url", "file:///C:/x"}}).isError);
        QVERIFY(run(*find(tools, "browser_scroll"), {{"direction", "sideways"}}).isError);
        QVERIFY(fake.requests.isEmpty());
    }

    // Models name arguments their own way: the common names and shapes are understood.
    void argumentsModelsUse()
    {
        FakeBrowser fake;
        auto tools = BrowserTool::all([&fake]() -> IBrowser * { return &fake; });
        auto last = [&] { return fake.requests.last(); };

        // A click by a point of the screenshot (numbers as strings), by text, by a text in `ref`.
        QVERIFY(!run(*find(tools, "browser_click"), {{"x", "503"}, {"y", "455"}}).isError);
        QCOMPARE(last().second["x"].toInt(), 503);
        QCOMPARE(last().second["y"].toInt(), 455);
        QCOMPARE(last().second["ref"].toInt(), 0);
        QVERIFY(!run(*find(tools, "browser_click"), {{"coordinate", QJsonArray{10, 20}}}).isError);
        QCOMPARE(last().second["y"].toInt(), 20);
        QVERIFY(!run(*find(tools, "browser_click"), {{"text", "Další »"}}).isError);
        QCOMPARE(last().second["target"].toString(), QStringLiteral("Další »"));
        QVERIFY(!run(*find(tools, "browser_click"), {{"ref", "Next"}}).isError);
        QCOMPARE(last().second["target"].toString(), QStringLiteral("Next"));
        QVERIFY(!run(*find(tools, "browser_click"), {{"ref", "12"}}).isError);
        QCOMPARE(last().second["ref"].toInt(), 12);
        QVERIFY(!run(*find(tools, "browser_hover"), {{"element", 4}}).isError);
        QCOMPARE(last().first, QStringLiteral("hover"));
        QCOMPARE(last().second["ref"].toInt(), 4);

        // A script as `expression`, a key as `key`, typing into the focused field.
        QVERIFY(!run(*find(tools, "browser_eval"), {{"expression", "1+1"}}).isError);
        QCOMPARE(last().second["script"].toString(), QStringLiteral("1+1"));
        QVERIFY(!run(*find(tools, "browser_press"), {{"key", "Tab"}}).isError);
        QCOMPARE(last().second["keys"].toString(), QStringLiteral("Tab"));
        QVERIFY(
            !run(*find(tools, "browser_press"), {{"keys", QJsonArray{"Control", "a"}}}).isError);
        QCOMPARE(last().second["keys"].toString(), QStringLiteral("Control+a"));
        QVERIFY(!run(*find(tools, "browser_type"), {{"value", "abc"}, {"submit", "true"}}).isError);
        QCOMPARE(last().second["text"].toString(), QStringLiteral("abc"));
        QCOMPARE(last().second["ref"].toInt(), 0);
        QVERIFY(last().second["submit"].toBool());

        // Scrolling by direction, waiting a while, an address to navigate to, tabs listed.
        QVERIFY(!run(*find(tools, "browser_scroll"), {{"direction", "up"}}).isError);
        QCOMPARE(last().second["pixels"].toInt(), -600);
        QVERIFY(!run(*find(tools, "browser_wait"), {{"time", "1"}}).isError);
        QCOMPARE(last().second["seconds"].toInt(), 1);
        QVERIFY(last().second["text"].toString().isEmpty());
        QVERIFY(!run(*find(tools, "browser_wait"), {{"timeout", 5000}, {"text", "Done"}}).isError);
        QCOMPARE(last().second["seconds"].toInt(), 5);
        QVERIFY(!run(*find(tools, "browser_navigate"), {{"url", "example.com/x"}}).isError);
        QCOMPARE(last().first, QStringLiteral("open"));
        QCOMPARE(last().second["url"].toString(), QStringLiteral("https://example.com/x"));
        QVERIFY(!run(*find(tools, "browser_navigate"), {{"action", "refresh"}}).isError);
        QCOMPARE(last().second["action"].toString(), QStringLiteral("reload"));
        QVERIFY(!run(*find(tools, "browser_tabs"), {}).isError);
        QCOMPARE(last().second["action"].toString(), QStringLiteral("list"));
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
        bridge.request("s1", "snapshot", {}, [&](const BrowserReply &r) {
            got = r;
            done = true;
        });
        QVERIFY(done && !got.ok);

        bridge.setAttached(true);
        QSignalSpy requested(&bridge, &BrowserBridge::requested);
        QSignalSpy active(&bridge, &BrowserBridge::activeChanged);
        done = false;
        bridge.request("s1", "click", {{"ref", 2}}, [&](const BrowserReply &r) {
            got = r;
            done = true;
        });
        QCOMPARE(requested.size(), 1);
        QVERIFY(bridge.active());
        const int id = requested[0][0].toInt();
        QCOMPARE(requested[0][1].toString(), QStringLiteral("s1"));
        QCOMPARE(requested[0][2].toString(), QStringLiteral("click"));
        QCOMPARE(requested[0][3].toMap()["ref"].toInt(), 2);
        QCOMPARE(bridge.activeSessions(), QStringList{"s1"});
        bridge.reply(id, true, "clicked");
        QVERIFY(done && got.ok);
        QCOMPARE(got.text, QStringLiteral("clicked"));
        bridge.reply(id, false, "late"); // answered already: ignored
        QCOMPARE(got.text, QStringLiteral("clicked"));
        QTRY_VERIFY(!bridge.active()); // lingers a moment, then off

        // Unanswered: times out.
        bridge.timeoutMs = 50;
        done = false;
        bridge.request("s1", "open", {{"url", "http://x"}}, [&](const BrowserReply &r) {
            got = r;
            done = true;
        });
        QTRY_VERIFY(done);
        QVERIFY(!got.ok);
        QVERIFY(got.error.contains("in time"));

        // Panel gone while a request waits: it fails.
        bridge.timeoutMs = 5000;
        done = false;
        bridge.request("s1", "snapshot", {}, [&](const BrowserReply &r) {
            got = r;
            done = true;
        });
        bridge.setAttached(false);
        QVERIFY(done && !got.ok);
    }

    // Every session has its own browser: requests carry the session (a subagent's goes to
    // its parent's), several sessions work at once, the draft's browser goes with the
    // session it becomes, a deleted session's requests fail.
    void browserPerSession()
    {
        BrowserBridge bridge;
        bridge.activeLingerMs = 50;
        bridge.setSessionResolver([](const QString &id) {
            return id == QLatin1String("child") ? QStringLiteral("a") : id;
        });
        bridge.setAttached(true);
        QSignalSpy requested(&bridge, &BrowserBridge::requested);
        int answers = 0;
        BrowserReply last;
        auto done = [&](const BrowserReply &r) {
            last = r;
            ++answers;
        };
        bridge.request("a", "open", {{"url", "http://a"}}, done);
        bridge.request("b", "open", {{"url", "http://b"}}, done);
        bridge.request("child", "snapshot", {}, done);
        QCOMPARE(requested.size(), 3);
        QCOMPARE(requested[0][1].toString(), QStringLiteral("a"));
        QCOMPARE(requested[1][1].toString(), QStringLiteral("b"));
        QCOMPARE(requested[2][1].toString(), QStringLiteral("a"));  // the subagent: its parent's
        QCOMPARE(bridge.activeSessions(), (QStringList{"a", "b"})); // both at once
        bridge.reply(requested[1][0].toInt(), true, "b opened");
        QCOMPARE(answers, 1);
        QTRY_COMPARE(bridge.activeSessions(), QStringList{"a"}); // b lingers, then rests

        // Deleting a session fails its pending requests and closes its browser.
        QSignalSpy closed(&bridge, &BrowserBridge::sessionClosed);
        bridge.closeSession("a");
        QCOMPARE(answers, 3);
        QVERIFY(!last.ok);
        QCOMPARE(closed.size(), 1);
        QTRY_VERIFY(bridge.activeSessions().isEmpty());

        // The draft's browser becomes the new session's.
        QSignalSpy renamed(&bridge, &BrowserBridge::sessionRenamed);
        bridge.request("", "open", {{"url", "http://d"}}, done);
        QCOMPARE(bridge.activeSessions(), QStringList{""});
        bridge.adoptDraft("new");
        QCOMPARE(renamed.size(), 1);
        QCOMPARE(renamed[0][1].toString(), QStringLiteral("new"));
        QCOMPARE(bridge.activeSessions(), QStringList{"new"});
        bridge.closeSession("new"); // its pending request goes with it
        QCOMPARE(answers, 4);
    }

    // A restart (or a crash: nothing is done at exit) finds the sessions' tabs and profiles.
    void storeKeepsBrowsersOverARestart()
    {
        QTemporaryDir dir;
        const QString root = dir.filePath("browser");
        const auto tabs = [](const QString &url) {
            return QVariantMap{
                {"tabs", QVariantList{QVariantMap{{"url", url}, {"title", "T"}, {"agent", true}},
                                      QVariantMap{{"url", ""}}}},
                {"current", 7}};
        };
        QString profileA;
        {
            BrowserBridge bridge;
            QVERIFY(bridge.profileFor("a").isEmpty()); // not opened: memory only
            bridge.saveTabs("a", tabs("http://a"));
            QVERIFY(bridge.savedTabs("a").isEmpty());

            QVERIFY(bridge.store().open(root));
            bridge.saveTabs("empty", {{"tabs", QVariantList{QVariantMap{{"url", ""}}}}});
            QVERIFY(bridge.savedTabs("empty").isEmpty());
            bridge.saveTabs("a", tabs("http://a"));
            profileA = bridge.profileFor("a").value("path").toString();
            QVERIFY(QDir(profileA).exists());
            QCOMPARE(bridge.profileFor("a").value("path").toString(), profileA);
            bridge.saveTabs("b", tabs("http://b"));
            QVERIFY(bridge.profileFor("b").value("path").toString() != profileA);
            // The draft's browser goes with the session it becomes; the next draft is new.
            bridge.saveTabs("", tabs("http://draft"));
            const QString draft = bridge.profileFor("").value("path").toString();
            bridge.adoptDraft("c");
            QCOMPARE(bridge.profileFor("c").value("path").toString(), draft);
            QVERIFY(bridge.savedTabs("").isEmpty());
            QVERIFY(bridge.profileFor("").value("path").toString() != draft);
            bridge.closeSession("b");

            // A second running app does not share the profiles.
            BrowserStore second;
            QVERIFY(!second.open(root));
            QVERIFY(!second.persistent());
        }
        BrowserStore store;
        QVERIFY(store.open(root));
        const QVariantMap a = store.tabs("a");
        QCOMPARE(a.value("tabs").toList().size(), 2);
        QCOMPARE(a.value("tabs").toList()[0].toMap().value("url").toString(), QString("http://a"));
        QVERIFY(a.value("tabs").toList()[0].toMap().value("agent").toBool());
        QCOMPARE(a.value("current").toInt(), 1); // within the tabs
        QCOMPARE(store.profile("a").value("path").toString(), profileA);
        QVERIFY(store.tabs("b").isEmpty());
        QCOMPARE(QDir(root + "/profiles").entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 4);
        // "c" was deleted while the app was not looking; b's folder has no owner.
        store.cleanup([](const QString &id) { return id == "a"; });
        QVERIFY(store.tabs("c").isEmpty());
        QTRY_COMPARE(QDir(root + "/profiles").entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(),
                     2); // a and the draft
        QVERIFY(QDir(profileA).exists());
        // Closing the tabs keeps the logins.
        store.setTabs("a", {});
        QVERIFY(store.tabs("a").isEmpty());
        QCOMPARE(store.profile("a").value("path").toString(), profileA);
    }

    // The cookies Chromium has not saved yet survive a crash; saved ones leave the file.
    void journalKeepsTheNewestCookies()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("recent.json");
        QNetworkCookie host("sid", "token-1");
        host.setDomain("app.example.com");
        host.setPath("/");
        host.setHttpOnly(true);
        host.setSecure(true);
        host.setSameSitePolicy(QNetworkCookie::SameSite::Lax);
        QNetworkCookie wide("lang", "cs");
        wide.setDomain(".example.com");
        wide.setPath("/shop");
        {
            CookieJournal j(file);
            QVERIFY(j.pending().isEmpty());
            j.note(host, false);
            host.setValue("token-2"); // renewed: only the newest counts
            j.note(host, false);
            j.note(wide, true);
            QTRY_VERIFY(QFile::exists(file)); // written while it runs, not at exit
        }
        CookieJournal j(file);
        QCOMPARE(j.pending().size(), 2);
        const QNetworkCookie c = j.pending()[0].cookie;
        QCOMPARE(c.value(), QByteArray("token-2"));
        QCOMPARE(c.domain(), QString("app.example.com"));
        QVERIFY(c.isHttpOnly() && c.isSecure());
        QCOMPARE(c.sameSitePolicy(), QNetworkCookie::SameSite::Lax);
        QVERIFY(!j.pending()[0].removed);
        QVERIFY(j.pending()[1].removed);
        // One host's cookie names no domain, a site-wide one does.
        QCOMPARE(CookieJournal::originOf(c), QUrl("https://app.example.com/"));
        QVERIFY(CookieJournal::forOrigin(c).domain().isEmpty());
        const QNetworkCookie w = j.pending()[1].cookie;
        QCOMPARE(CookieJournal::originOf(w), QUrl("https://example.com/shop"));
        QCOMPARE(CookieJournal::forOrigin(w).domain(), QString(".example.com"));
        // A crash right after the start still finds them; a minute later they are gone.
        j.flush();
        QCOMPARE(CookieJournal(file).pending().size(), 2);
        j.keepMs = 0;
        j.flush();
        QVERIFY(!QFile::exists(file));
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
        bridge.request("s1", "open", {{"url", "http://x"}}, done);
        bridge.request("s1", "snapshot", {}, done);
        QCOMPARE(open.size(), 1); // one opening for both
        QCOMPARE(answers, 0);
        QCOMPARE(requested.size(), 0);
        bridge.setAttached(true); // the panel came up
        QCOMPARE(requested.size(), 2);
        QCOMPARE(requested[0][2].toString(), QStringLiteral("open"));
        bridge.reply(requested[0][0].toInt(), true, "opened");
        bridge.reply(requested[1][0].toInt(), true, "page");
        QCOMPARE(answers, 2);
        QVERIFY(got.ok);

        // It never comes up: the waiting request fails instead of hanging.
        bridge.setAttached(false);
        bridge.openTimeoutMs = 50;
        answers = 0;
        bridge.request("s1", "snapshot", {}, done);
        QTRY_COMPARE(answers, 1);
        QVERIFY(!got.ok);
        QVERIFY(got.error.contains("did not open"));
    }
};

QTEST_GUILESS_MAIN(TestBrowserTools)
#include "test_browser_tools.moc"
