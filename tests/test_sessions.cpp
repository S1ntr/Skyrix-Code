#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTranslator>
#include <QtTest>
#include <memory>

#include "FakeHttpServer.h"
#include "app/SessionManager.h"
#include "app/StatsController.h"
#include "app/TranscriptModel.h"
#include "core/Attachments.h"
#include "core/Database.h"
#include "core/PermissionService.h"
#include "core/SessionStore.h"
#include "core/Skills.h"
#include "core/UsageStore.h"
#include "lsp/LspHost.h"
#include "mcp/McpHost.h"
#include "providers/ProviderRegistry.h"
#include "providers/anthropic/AnthropicProvider.h"
#include "providers/claude_cli/ClaudeCliProvider.h"
#include "tools/ToolRegistry.h"

using namespace skyrix;

// A sandbox service without git: "creates" a folder, counts apply/discard calls.
struct FakeSandbox : skyrix::ISandbox {
    QString dir;
    int applied = 0, discarded = 0;
    void create(const QString &, const QString &, const QString &, Created done) override
    {
        QDir().mkpath(dir);
        QTimer::singleShot(10, [this, done] { done({dir, "base-1", "skyrix/fix-1"}, {}); });
    }
    void changes(const QString &, const QString &, Changes done) override { done({"a.txt"}); }
    void apply(const QString &, const skyrix::SandboxInfo &, Applied done) override
    {
        ++applied;
        done({"a.txt"}, "base-2", {});
    }
    void discard(const QString &, const skyrix::SandboxInfo &, Done done) override
    {
        ++discarded;
        done({});
    }
};

// A source like the Claude plan whose turns the test drives.
struct DrivenStream : ProviderStream {
    using ProviderStream::ProviderStream;
    QStringList steered; // ids of the messages sent into the turn
    bool cancelled = false;
    bool steer(const QString &id, const QJsonArray &) override
    {
        steered << id;
        return true;
    }
    QString accountId() const override { return QStringLiteral("acc-1"); }
    void cancel() override
    {
        cancelled = true;
        emit finished(false, {}, {});
    }
    void done(const QString &text)
    {
        emit finished(true, QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}, "end_turn");
    }
    void limit()
    {
        AgentEvent err;
        err.type = AgentEvent::Type::Error;
        err.errorType = "usage_limit";
        err.text = "You've hit your 5-hour limit";
        emit event(err);
        emit finished(false, {}, {});
    }
};
struct DrivenProvider : IProvider {
    QList<ChatRequest> requests;
    QPointer<DrivenStream> s;
    QString id() const override { return "cli-driven"; }
    QString displayName() const override { return "CLI"; }
    QList<ModelInfo> models() const override
    {
        ModelInfo m;
        m.id = "sub:driven:a";
        m.provider = "cli-driven";
        return {m};
    }
    bool isConfigured() const override { return true; }
    void setApiKey(const QString &) override {}
    void setModels(QList<ModelInfo>) override {}
    void setBaseUrl(const QString &) override {}
    bool runsOwnTools() const override { return true; }
    bool acceptsHostTools() const override { return true; }
    bool takesNote() const override { return true; }
    void testConnection(std::function<void(bool, QString)> done) override { done(true, {}); }
    ProviderStream *stream(const ChatRequest &r, QObject *parent) override
    {
        requests << r;
        s = new DrivenStream(parent);
        return s;
    }
};
struct DrivenEnv {
    QTemporaryDir dir;
    Database db{dir.filePath("d.db"), QStringLiteral("sessions-driven")};
    ProviderRegistry registry;
    DrivenProvider *cli;
    StatsController stats{db.connectionName()};
    DrivenEnv()
    {
        auto owned = std::make_unique<DrivenProvider>();
        cli = owned.get();
        registry.add(std::move(owned));
        QDir().mkpath(dir.filePath("proj"));
    }
};

class TestSessions : public QObject {
    Q_OBJECT

    static QByteArray fixture(const char *name)
    {
        QFile f(QFINDTESTDATA(QStringLiteral("fixtures/") + QLatin1String(name)));
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    }
    static FakeHttpServer::Response sse(const char *name)
    {
        return {200, {{"Content-Type", "text/event-stream"}}, fixture(name)};
    }

    struct Env {
        QTemporaryDir dir;
        Database db{dir.filePath("t.db"), QStringLiteral("sessions-test")};
        FakeHttpServer server;
        QNetworkAccessManager nam;
        ProviderRegistry registry;
        StatsController stats{db.connectionName()};
        QString projectDir = dir.filePath("proj");
        Env()
        {
            auto p = std::make_unique<anthropic::Provider>(&nam, QUrl(server.baseUrl()));
            p->setApiKey("sk-test");
            ModelInfo m;
            m.id = "claude-opus-5-5";
            m.provider = "anthropic";
            m.thinking = ThinkingMode::AdaptiveOnly;
            p->setModels({m});
            registry.add(std::move(p));
            QDir().mkpath(projectDir + "/.git");
            QFile head(projectDir + "/.git/HEAD");
            head.open(QIODevice::WriteOnly);
            head.write("ref: refs/heads/feature/x\n");
        }
        // The model's context window as the provider reports it (0 = unknown).
        void setWindow(qint64 tokens)
        {
            ModelInfo m;
            m.id = "claude-opus-5-5";
            m.provider = "anthropic";
            m.thinking = ThinkingMode::AdaptiveOnly;
            m.contextWindow = tokens;
            registry.provider("anthropic")->setModels({m});
        }
    };
    static QJsonArray sentMessages(const FakeHttpServer &server, int i)
    {
        return QJsonDocument::fromJson(server.requests()[i].body).object()["messages"].toArray();
    }
    static QString lastUserText(const QJsonArray &messages)
    {
        QString out;
        for (const auto &b : messages.last().toObject()["content"].toArray())
            out += b.toObject()["text"].toString();
        return out;
    }

    static bool waitIdle(SessionManager &sm)
    {
        return QTest::qWaitFor([&sm] { return !sm.running(); }, 5000);
    }

    QTranslator m_plurals;

private slots:
    void initTestCase()
    {
        // As the app does in English: plural forms ("1 line" / "%n lines") and dates.
        QVERIFY(m_plurals.load(QStringLiteral(":/i18n/skyrix_en")));
        QCoreApplication::installTranslator(&m_plurals);
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    }

    void transcriptBatchesText()
    {
        TranscriptModel t;
        QSignalSpy changed(&t, &QAbstractItemModel::dataChanged);
        TranscriptModel::Item a{QStringLiteral("assistant")};
        a.streaming = true;
        const int row = t.append(a);
        t.appendText(row, "a");
        t.appendText(row, "b");
        QCOMPARE(changed.count(), 0); // batched
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(t.data(t.index(row), TranscriptModel::TextRole).toString(), QStringLiteral("ab"));
        t.appendText(row, "c");
        t.reset({});
        QTest::qWait(80); // pending flush must not touch removed rows
        QCOMPARE(t.rowCount(), 0);
    }

    void transcriptViewShowsOnlyShownRows()
    {
        TranscriptModel t;
        const auto add = [&t](const char *kind) { return t.append({QString::fromLatin1(kind)}); };
        add("user");
        add("tool");
        add("tool");
        TranscriptView *v = t.visible();
        QCOMPARE(v->rowCount(), 3); // a run still going is not folded
        add("assistant");           // a message after it: the run folds to its first row
        QCOMPARE(v->rowCount(), 3);
        QCOMPARE(v->data(v->index(2, 0), TranscriptModel::SourceRowRole).toInt(), 3);
        v->toggleGroup(v->data(v->index(1, 0), TranscriptModel::SourceRowRole).toInt());
        QCOMPARE(v->rowCount(), 4); // opened
        t.toggleGroup(1);
        QCOMPARE(v->rowCount(), 3);
        t.reset({});
        QCOMPARE(v->rowCount(), 0);
    }

    void storeReadsWhatNoAnswerFollowed()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("s.db"), "since-answer");
        SessionStore store(db.connectionName());
        const QDateTime t = QDateTime::currentDateTime();
        QVERIFY(store.addProject({"p1", "P", "/tmp/p", t, true}));
        QVERIFY(store.addSession({"s1", "p1", "T", "m", "anthropic", "high", "ask", t, t}));
        const auto put = [&](const char *role, const char *text, const char *stop = "") {
            MessageRecord m;
            m.sessionId = "s1";
            m.role = QString::fromLatin1(role);
            m.stopReason = QString::fromLatin1(stop);
            m.content = QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}};
            QVERIFY(store.appendMessage(m));
        };
        put("user", "a");
        put("assistant", "b");
        QVERIFY(store.messagesSinceAnswer("s1").isEmpty());
        put("user", "c");
        put("user", "d");
        QList<MessageRecord> open = store.messagesSinceAnswer("s1");
        QCOMPARE(open.size(), 2);
        QCOMPARE(open[0].content[0].toObject()["text"].toString(), QStringLiteral("c"));
        QCOMPARE(open[1].seq, 4);
        put("assistant", "partial", "interrupted");
        QVERIFY(store.messagesSinceAnswer("s1").isEmpty());
        QCOMPARE(store.messagesSinceAnswer("s1", true).size(), 2); // the cut answer does not count
    }

    void helpers()
    {
        const QDateTime now(QDate(2026, 12, 4), QTime(12, 0));
        QCOMPARE(SessionManager::relativeTime(now.addSecs(-10), now), QStringLiteral("now"));
        QCOMPARE(SessionManager::relativeTime(now.addSecs(-300), now), QStringLiteral("5m"));
        QCOMPARE(SessionManager::relativeTime(now.addSecs(-7200), now), QStringLiteral("2h"));
        QCOMPARE(SessionManager::relativeTime(now.addDays(-2), now), QStringLiteral("Wed"));
        QCOMPARE(SessionManager::relativeTime(now.addDays(-20), now), QStringLiteral("14 Nov"));
        QCOMPARE(SessionManager::titleFrom("\n  Fix the build  \nmore"),
                 QStringLiteral("Fix the build"));
        QVERIFY(SessionManager::titleFrom(QString(100, 'a')).endsWith(QChar(0x2026)));
        const QString home = QDir::homePath();
        QCOMPARE(SessionManager::displayPath(home), QStringLiteral("~"));
        QCOMPARE(SessionManager::displayPath(home + "/Desktop/app"),
                 QDir::toNativeSeparators(QStringLiteral("~/Desktop/app")));
        QCOMPARE(SessionManager::displayPath(home + "x/app"),
                 QDir::toNativeSeparators(home + "x/app"));

        // Consecutive user turns (after a failed turn) are merged only when sending.
        QList<MessageRecord> msgs(3);
        msgs[0].role = "user";
        msgs[0].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "a"}}};
        msgs[1].role = "user";
        msgs[1].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "b"}}};
        msgs[2].role = "assistant";
        msgs[2].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "c"}}};
        const QJsonArray h = SessionManager::buildHistory(msgs);
        QCOMPARE(h.size(), 2);
        QCOMPARE(h[0].toObject()["content"].toArray().size(), 2);
    }

    void storeMigratesAndPersists()
    {
        QTemporaryDir dir;
        {
            Database db(dir.filePath("s.db"), "store-test");
            QVERIFY(db.isOpen());
            SessionStore store(db.connectionName());
            QVERIFY(store.addProject({"p1", "P", "/tmp/p", QDateTime::currentDateTime(), true}));
            QVERIFY(!store.addProject(
                {"p2", "P", "/tmp/p", QDateTime::currentDateTime(), true})); // unique path
            const QDateTime t = QDateTime::currentDateTime();
            QVERIFY(store.addSession({"s1", "p1", "T", "m", "anthropic", "high", "ask", t, t}));
            MessageRecord m;
            m.sessionId = "s1";
            m.role = "user";
            m.content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "x"}}};
            QVERIFY(store.appendMessage(m));
            QCOMPARE(m.seq, 1);
            QVERIFY(store.appendMessage(m));
            QCOMPARE(m.seq, 2);
        }
        {
            Database db(dir.filePath("s.db"), "store-test2"); // reopen: migrations are idempotent
            QVERIFY(db.isOpen());
            SessionStore store(db.connectionName());
            QCOMPARE(store.messages("s1").size(), 2);
            QVERIFY(store.removeProject("p1"));
            QVERIFY(!store.session("s1"));
            QCOMPARE(store.messages("s1").size(), 0);
        }
    }

    void permissionRulesPersistAndReachClaudeCode()
    {
        using R = PermissionService::Rule;
        const QList<R> rules{{"allow", "shell", "npm test*"},
                             {"deny", "shell", "rm -rf*"},
                             {"allow", "edit", "src/*"},
                             {"deny", "web", "ads.example.com"},
                             {"deny", "shell", "a*b*"}, // not expressible: left out
                             {"allow", "read", ""}};
        QCOMPARE(SessionManager::cliRules(rules, "allow"),
                 QStringList({"Bash(npm test:*)", "Edit(src/**)", "Write(src/**)", "Read"}));
        QCOMPARE(SessionManager::cliRules(rules, "deny"),
                 QStringList({"Bash(rm -rf:*)", "WebFetch(domain:ads.example.com)"}));

        Env env;
        {
            SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
            sm.setPermissionRules(
                {QVariantMap{{"action", "deny"}, {"tool", "shell"}, {"pattern", "rm*"}}});
            QCOMPARE(sm.permissionRules().size(), 1);
        }
        SessionManager again(env.db.connectionName(), &env.registry, &env.stats);
        QCOMPARE(again.permissionRules().first().toMap()["pattern"].toString(), QString("rm*"));
    }

    void sideChatKnowsTheMainSessionAndOnlyReads()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        QVERIFY(!sm.openSide()); // no session yet
        QVERIFY(sm.send("Rename the config loader"));
        QVERIFY(waitIdle(sm));
        const QString main = sm.currentSessionId();

        QSignalSpy shown(&sm, &SessionManager::sideRequested);
        QVERIFY(sm.send("/sidechat what does it load?"));
        QCOMPARE(shown.count(), 1);
        QTRY_VERIFY(!sm.side()["running"].toBool() && env.server.requests().size() == 2);
        QCOMPARE(sm.currentSessionId(), main); // the main session stays open
        QVERIFY(sm.side()["exists"].toBool());
        QCOMPARE(sm.sideTranscript()->rowCount(), 3); // question, thinking, answer

        // The side request: the main conversation in its system prompt, reading tools only.
        const QJsonObject body = QJsonDocument::fromJson(env.server.requests()[1].body).object();
        const QString system =
            QJsonDocument(body["system"].toArray()).toJson() + body["system"].toString();
        QVERIFY2(system.contains("Rename the config loader"), qPrintable(system.left(400)));
        QVERIFY(system.contains("Hello there."));
        QStringList tools;
        for (const auto &t : body["tools"].toArray())
            tools << t.toObject()["name"].toString();
        QVERIFY(tools.contains("read_file"));
        QVERIFY(!tools.contains("write_file") && !tools.contains("shell") &&
                !tools.contains("ask_user"));

        // Hidden from the sidebar; its own model; gone with the main session.
        const QVariantList sessions = sm.projects().first().toMap()["sessions"].toList();
        QCOMPARE(sessions.size(), 1);
        sm.setSideModel("claude-sonnet-5-5");
        QCOMPARE(sm.side()["model"].toString(), QStringLiteral("claude-sonnet-5-5"));
        QCOMPARE(sm.model(), QStringLiteral("claude-opus-5-5"));
        const QString side = sm.side()["id"].toString();

        // The agents write to each other: the side chat's message reaches the main agent
        // as its next turn; after a few rounds without the user they stop.
        for (int i = 0; i < 6; ++i)
            env.server.enqueue(sse("anthropic_text_turn.sse"));
        ITool *toMain = sm.tools()->find("send_to_main");
        QVERIFY(toMain);
        QVERIFY(!sm.tools()->find("send_to_side_chat")->spec().name.isEmpty());
        auto call = [&](const QString &text) {
            ToolJob *job = toMain->start({{"message", text}}, {env.projectDir, side}, this);
            ToolResult result{QStringLiteral("no result"), true, {}};
            bool got = false;
            connect(job, &ToolJob::finished, this, [&](const ToolResult &r) {
                result = r;
                got = true;
            });
            QTest::qWaitFor([&] { return got; }, 2000);
            return result;
        };
        QVERIFY(!call("The loader reads config.toml first.").isError);
        QTRY_VERIFY(env.server.requests().size() == 3);
        QVERIFY(waitIdle(sm));
        const QJsonArray mainMsgs =
            QJsonDocument::fromJson(env.server.requests()[2].body).object()["messages"].toArray();
        QVERIFY(QJsonDocument(mainMsgs.last().toObject())
                    .toJson()
                    .contains("Message from the side chat"));
        for (int i = 1; i < 6; ++i)
            QVERIFY(!call("more").isError);
        QVERIFY(call("one too many").isError);
        QVERIFY(sm.sendSide("thanks")); // the user writes: the limit starts over
        QVERIFY(!call("again").isError);
        QTRY_VERIFY_WITH_TIMEOUT(!sm.running() && !sm.side()["running"].toBool(), 10000);
        sm.deleteSession(main);
        SessionStore store(env.db.connectionName());
        QVERIFY(!store.session(side));
    }

    void sendStreamsPersistsAndResendsHistory()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        QCOMPARE(sm.model(), QStringLiteral("claude-opus-5-5"));

        const QString pid = sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        QVERIFY(!pid.isEmpty());
        QCOMPARE(sm.currentProjectId(), pid);
        const QVariantMap proj = sm.projects().first().toMap();
        QCOMPARE(proj["branch"].toString(), QStringLiteral("feature/x"));

        QVERIFY(sm.send("Say hi\nplease"));
        QVERIFY(sm.running());
        const QString sid = sm.currentSessionId();
        QVERIFY(!sid.isEmpty());
        QVERIFY(waitIdle(sm));

        auto *t = sm.transcript();
        QCOMPARE(t->rowCount(), 3); // user, thinking, assistant
        auto kind = [t](int r) {
            return t->data(t->index(r, 0), TranscriptModel::KindRole).toString();
        };
        auto text = [t](int r) {
            return t->data(t->index(r, 0), TranscriptModel::TextRole).toString();
        };
        QCOMPARE(kind(1), QStringLiteral("thinking"));
        QCOMPARE(text(1), QStringLiteral("Simple greeting."));
        QCOMPARE(kind(2), QStringLiteral("assistant"));
        QCOMPARE(text(2), QStringLiteral("Hello there."));
        QVERIFY(!t->data(t->index(2, 0), TranscriptModel::StreamingRole).toBool());

        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sid);
        QCOMPARE(msgs.size(), 2);
        QCOMPARE(msgs[1].role, QStringLiteral("assistant"));
        QCOMPARE(msgs[1].content[0].toObject()["signature"].toString(), QStringLiteral("SIG123"));
        QCOMPARE(store.session(sid)->title, QStringLiteral("Say hi"));

        UsageStore usage(env.db.connectionName());
        const UsageTotals tot = usage.totals(QDateTime::fromMSecsSinceEpoch(0));
        QCOMPARE(tot.requests, 1);
        QCOMPARE(tot.usage.inputTokens, 50);

        QVERIFY(sm.send("again"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.server.requests().size(), 2);
        const QJsonObject body = QJsonDocument::fromJson(env.server.requests()[1].body).object();
        const QJsonArray sent = body["messages"].toArray();
        QCOMPARE(sent.size(), 3);
        QCOMPARE(sent[1].toObject()["content"].toArray()[0].toObject()["signature"].toString(),
                 QStringLiteral("SIG123"));
        QVERIFY(body["system"].toString().contains(QStringLiteral("Skyrix")) ||
                QJsonDocument(body["system"].toArray()).toJson().contains("Skyrix"));
        QCOMPARE(store.messages(sid).size(), 4);

        // A fresh manager rebuilds the transcript from stored turns.
        SessionManager sm2(env.db.connectionName(), &env.registry, &env.stats);
        sm2.openSession(sid);
        QCOMPARE(sm2.transcript()->rowCount(), 6);
    }

    void renameAndSearch()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        {
            QFile f(QDir(env.projectDir).filePath("AGENTS.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("Always run the linter.");
        }
        QVERIFY(sm.send("fix the 100% width bug in the sidebar"));
        QVERIFY(waitIdle(sm));
        // Project memory goes into the system prompt.
        QVERIFY(env.server.requests()[0].body.contains("Always run the linter."));
        const QString id = sm.currentSessionId();
        sm.renameSession(id, "  Sidebar   layout ");
        QCOMPARE(sm.projects()[0].toMap()["sessions"].toList()[0].toMap()["title"].toString(),
                 QString("Sidebar layout"));
        sm.renameSession(id, "   ");                // empty keeps the title
        QVERIFY(sm.backgroundCommands().isEmpty()); // nothing runs in the background
        sm.stopBackground("bg1");                   // unknown id: no effect
        QCOMPARE(SessionStore(env.db.connectionName()).session(id)->title,
                 QString("Sidebar layout"));

        const auto sessionsOf = [&sm](const QString &q) {
            const QVariantList ps = sm.searchSessions(q);
            return ps.isEmpty() ? QVariantList{} : ps[0].toMap()["sessions"].toList();
        };
        QCOMPARE(sessionsOf("sdbr").size(), 1); // fuzzy title
        QCOMPARE(sessionsOf("sdbr")[0].toMap()["match"].toString(), QString("title"));
        QCOMPARE(sessionsOf("100% width")[0].toMap()["match"].toString(), QString("text"));
        QVERIFY(sm.searchSessions("nothing like this").isEmpty());
        QVERIFY(sm.searchSessions("10_%").isEmpty()); // LIKE wildcards are literal
        QCOMPARE(sm.searchSessions("").size(), sm.projects().size());
    }

    // The sidebar: pinned projects first (in the order pinned), then the most recent.
    void pinnedProjectsComeFirst()
    {
        Env env;
        const QDateTime t0 = QDateTime::currentDateTime().addDays(-1);
        {
            SessionStore store(env.db.connectionName());
            QVERIFY(store.addProject({"a", "A", "/tmp/a", t0, true}));
            QVERIFY(store.addProject({"b", "B", "/tmp/b", t0.addSecs(60), true}));
            QVERIFY(store.addProject({"c", "C", "/tmp/c", t0.addSecs(120), true}));
        }
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        const auto order = [&sm] {
            QStringList ids;
            for (const QVariant &p : sm.projects())
                ids << p.toMap()["id"].toString() + (p.toMap()["pinned"].toBool() ? "*" : "");
            return ids.join(' ');
        };
        QCOMPARE(order(), QString("c b a"));
        sm.setPinned("a", true);
        QCOMPARE(order(), QString("a* c b"));
        sm.setPinned("b", true);
        QCOMPARE(order(), QString("a* b* c"));
        sm.setPinned("b", true); // already pinned: keeps its place
        QCOMPARE(order(), QString("a* b* c"));
        sm.setPinned("a", false);
        QCOMPARE(order(), QString("b* c a"));
        sm.setPinned("missing", true); // unknown id: nothing happens
        QCOMPARE(order(), QString("b* c a"));
        QCOMPARE(SessionStore(env.db.connectionName()).projects()[1].pinnedAt > 0, true);
        QVERIFY(!sm.projects()[0].toMap()["active"].toBool());
    }

    void historyStartsAtCompactBoundary()
    {
        auto msg = [](int seq, const char *role, const QJsonArray &content) {
            MessageRecord m;
            m.seq = seq;
            m.role = QString::fromLatin1(role);
            m.content = content;
            return m;
        };
        auto text = [](const char *t) {
            return QJsonArray{QJsonObject{{"type", "text"}, {"text", QString::fromLatin1(t)}}};
        };
        QJsonObject boundary{{"type", "text"},
                             {"text", "SUMMARY"},
                             {"skyrix_compact", true},
                             {"skyrix_summary", "s"},
                             {"skyrix_keep_from", 3}};
        QList<MessageRecord> rows{msg(1, "user", text("a")), msg(2, "assistant", text("b")),
                                  msg(3, "user", text("c")), msg(4, "user", QJsonArray{boundary}),
                                  msg(5, "assistant", text("d"))};
        const QJsonArray h = SessionManager::buildHistory(rows);
        QCOMPARE(h.size(), 2);
        // Summary first, then the kept turn, merged into one user message; keys stripped.
        const QJsonArray first = h[0].toObject()["content"].toArray();
        QCOMPARE(first.size(), 2);
        QCOMPARE(first[0].toObject()["text"].toString(), QString("SUMMARY"));
        QVERIFY(!first[0].toObject().contains("skyrix_compact"));
        QCOMPARE(first[1].toObject()["text"].toString(), QString("c"));
        QCOMPARE(h[1].toObject()["role"].toString(), QString("assistant"));

        // The boundary is a separator in the transcript, not a user message.
        const auto items = SessionManager::itemsFromMessages(rows);
        QStringList kinds;
        for (const auto &it : items)
            kinds << it.kind;
        QCOMPARE(kinds, QStringList({"user", "assistant", "user", "compact", "assistant"}));
        QCOMPARE(items[3].text, QString("s"));

        // The room kept for the answer: the output budget within 10–30 % of the window.
        QCOMPARE(SessionManager::compactReserve(200000, 64000), qint64(60000));
        QCOMPARE(SessionManager::compactReserve(1000000, 64000), qint64(100000));
        QCOMPARE(SessionManager::compactReserve(200000, 32000), qint64(32000));
    }

    void autoCompactsBeforeAFullRequest()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse")); // first turn
        env.server.enqueue(sse("anthropic_text_turn.sse")); // the summary
        env.server.enqueue(sse("anthropic_text_turn.sse")); // second turn
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        QVERIFY(sm.send("first"));
        QVERIFY(waitIdle(sm));
        const qint64 before = sm.contextTokens();
        QVERIFY(before > 0);

        env.setWindow(50); // now any request is "too big"
        QVERIFY(sm.send("again"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.server.requests().size(), 3);
        QVERIFY(lastUserText(sentMessages(env.server, 1)).contains("Write a summary"));
        // The turn goes on from the summary; the new prompt is kept verbatim after it.
        const QJsonArray sent = sentMessages(env.server, 2);
        QCOMPARE(sent.size(), 1);
        const QJsonArray blocks = sent[0].toObject()["content"].toArray();
        QVERIFY(blocks[0].toObject()["text"].toString().startsWith("This conversation continues"));
        QVERIFY(blocks[0].toObject()["text"].toString().contains("Hello there."));
        QCOMPARE(blocks.last().toObject()["text"].toString(), QString("again"));

        auto *t = sm.transcript();
        QStringList kinds;
        for (int r = 0; r < t->rowCount(); ++r)
            kinds << t->data(t->index(r, 0), TranscriptModel::KindRole).toString();
        QVERIFY2(kinds.contains("compact"), qPrintable(kinds.join(',')));
        QVERIFY(!sm.canRetry());
    }

    void failedCompactionKeepsTheHistory()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(
            {400,
             {{"Content-Type", "application/json"}},
             R"({"type":"error","error":{"type":"invalid_request_error","message":"no"}})"});
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        QVERIFY(sm.send("first"));
        QVERIFY(waitIdle(sm));
        env.setWindow(50);
        QVERIFY(sm.send("again"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.server.requests().size(), 3);
        QCOMPARE(sentMessages(env.server, 2).size(), 3); // full history, no boundary
        SessionStore store(env.db.connectionName());
        for (const MessageRecord &m : store.messages(sm.currentSessionId()))
            QVERIFY(!SessionManager::isCompactBoundary(m));
    }

    void manualCompactCommand()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        QVERIFY(!sm.send("/compact")); // no session yet: nothing to compact
        QVERIFY(sm.send("first"));
        QVERIFY(waitIdle(sm));
        QVERIFY(sm.send("/compact keep the API names"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.server.requests().size(), 2);
        QVERIFY(lastUserText(sentMessages(env.server, 1)).contains("keep the API names"));
        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sm.currentSessionId());
        QCOMPARE(msgs.size(), 3); // first, reply, boundary: the command itself is not stored
        QVERIFY(SessionManager::isCompactBoundary(msgs.last()));
        QVERIFY(!sm.canRetry());

        SessionManager sm2(env.db.connectionName(), &env.registry, &env.stats);
        sm2.openSession(sm.currentSessionId());
        auto *t = sm2.transcript();
        QCOMPARE(t->data(t->index(t->rowCount() - 1, 0), TranscriptModel::KindRole).toString(),
                 QString("compact"));
        // After a restart Context shows the compacted estimate, not the last (long) usage.
        QCOMPARE(sm2.contextTokens(), sm.contextTokens());
        QVERIFY(sm2.contextTokens() != store.lastContextTokens(sm.currentSessionId()));
    }

    // A source that has reported no context (OpenCode reports it when a turn ends, some agents
    // never): the conversation's own size shows, marked as an estimate, until it does.
    void contextEstimatedUntilReported()
    {
        Env env;
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        SessionStore store(env.db.connectionName());
        const QString project = store.projects().first().id;
        const QDateTime t = QDateTime::currentDateTime();
        QVERIFY(store.addSession(
            {"cli", project, "T", "m", "opencode-subscription", "high", "ask", t, t}));
        for (const char *role : {"user", "assistant"}) {
            MessageRecord m;
            m.sessionId = "cli";
            m.role = QString::fromLatin1(role);
            m.content =
                QJsonArray{QJsonObject{{"type", "text"}, {"text", QString(4000, QChar('x'))}}};
            QVERIFY(store.appendMessage(m));
        }
        sm.openSession("cli");
        QVERIFY2(sm.contextTokens() >= 2000, qPrintable(QString::number(sm.contextTokens())));
        QVERIFY(sm.contextInfo().value("estimated").toBool());

        QVERIFY(store.setSetting("context.cli", "54321")); // what the agent reported
        QCOMPARE(sm.contextTokens(), qint64(54321));
        QVERIFY(!sm.contextInfo().value("estimated").toBool());
    }

    // A local model reads a long conversation for minutes before it answers: the status says
    // so with how far it got, and compacting shows its progress too.
    void localModelShowsProgress()
    {
        struct HeldStream : ProviderStream {
            using ProviderStream::ProviderStream;
            void cancel() override {}
        };
        struct LocalProvider : IProvider {
            QPointer<HeldStream> held;
            QString id() const override { return "local-test"; }
            QString displayName() const override { return "Local"; }
            QList<ModelInfo> models() const override
            {
                ModelInfo m;
                m.id = "small";
                m.provider = "local-test";
                return {m};
            }
            bool isConfigured() const override { return true; }
            void setApiKey(const QString &) override {}
            void setModels(QList<ModelInfo>) override {}
            void setBaseUrl(const QString &) override {}
            bool isLocal() const override { return true; }
            void testConnection(std::function<void(bool, QString)> done) override
            {
                done(true, {});
            }
            ProviderStream *stream(const ChatRequest &, QObject *parent) override
            {
                held = new HeldStream(parent);
                return held;
            }
            void answer(const QString &text)
            {
                AgentEvent start;
                start.type = AgentEvent::Type::BlockStart;
                start.blockKind = "text";
                emit held->event(start);
                AgentEvent delta;
                delta.type = AgentEvent::Type::TextDelta;
                delta.text = text;
                emit held->event(delta);
                emit held->finished(true, QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}},
                                    "end_turn");
            }
        };
        QTemporaryDir dir;
        Database db(dir.filePath("l.db"), "sessions-local");
        ProviderRegistry registry;
        auto owned = std::make_unique<LocalProvider>();
        LocalProvider *local = owned.get();
        registry.add(std::move(owned));
        StatsController stats(db.connectionName());
        QDir().mkpath(dir.filePath("proj"));
        SessionManager sm(db.connectionName(), &registry, &stats);
        sm.ensureModel();
        sm.addProject(dir.filePath("proj"));

        QVERIFY(sm.send(QString(40000, QChar('x')))); // ~10k tokens to read
        QTRY_VERIFY(local->held);
        QCOMPARE(sm.status(), QString("Reading the conversation"));
        const double reading = sm.progress();
        QVERIFY2(reading >= 0 && reading < 0.97, qPrintable(QString::number(reading)));
        local->answer("Done.");
        QVERIFY(waitIdle(sm));
        QCOMPARE(sm.progress(), -1.0);

        local->held = nullptr;
        QVERIFY(sm.send("/compact"));
        QTRY_VERIFY(local->held);
        QCOMPARE(sm.status(), QString("Compacting the conversation"));
        const double compacting = sm.progress();
        QVERIFY2(compacting >= 0 && compacting < 0.99, qPrintable(QString::number(compacting)));
        AgentEvent delta;
        delta.type = AgentEvent::Type::TextDelta;
        delta.text = QString(3000, QChar('s'));
        emit local->held->event(delta);
        QVERIFY(sm.progress() > std::max(compacting, 0.7)); // read, writing the summary
        local->answer("Summary.");
        QVERIFY(waitIdle(sm));
        auto *t = sm.transcript();
        QCOMPARE(t->data(t->index(t->rowCount() - 1, 0), TranscriptModel::KindRole).toString(),
                 QString("compact"));
    }

    void customSlashCommand()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QDir(env.projectDir).mkpath(".skyrix/commands");
        {
            QFile f(QDir(env.projectDir).filePath(".skyrix/commands/fix.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("---\ndescription: Fix a bug\n---\nFix $ARGUMENTS carefully.");
        }
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        bool listed = false;
        for (const QVariant &c : sm.slashCommandList())
            listed = listed || c.toMap()["name"].toString() == "fix";
        QVERIFY(listed);
        QVERIFY(sm.send("/fix the parser"));
        QVERIFY(waitIdle(sm));
        QVERIFY(lastUserText(sentMessages(env.server, 0)).contains("Fix the parser carefully."));
    }

    void skillsInPromptAndSlashInvocation()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        {
            QDir().mkpath(env.dir.filePath("skills/pdf"));
            QFile f(env.dir.filePath("skills/pdf/SKILL.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("---\nname: pdf\ndescription: Fill PDF forms.\n---\nSteps.\n");
        }
        SkillCatalog skills(env.dir.filePath("skills"), {});
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.setSkills(&skills);
        QVERIFY(sm.tools()->find("skill"));
        sm.ensureModel();
        sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        QVERIFY(sm.send("/pdf fill the tax form"));
        QVERIFY(waitIdle(sm));
        const QJsonObject body = QJsonDocument::fromJson(env.server.requests()[0].body).object();
        const QString system =
            body["system"].isString()
                ? body["system"].toString()
                : QString::fromUtf8(QJsonDocument(body["system"].toArray()).toJson());
        QVERIFY(system.contains("# Skills"));
        QVERIFY(system.contains("- pdf: Fill PDF forms."));
        bool hasTool = false;
        for (const auto &t : body["tools"].toArray())
            hasTool |= t.toObject()["name"].toString() == "skill";
        QVERIFY(hasTool);
        const QJsonArray content = body["messages"].toArray()[0].toObject()["content"].toArray();
        QCOMPARE(content.size(), 2);
        QVERIFY(content[1].toObject()["text"].toString().contains("Use the skill \"pdf\""));
        // The transcript shows only what the user typed.
        auto *t = sm.transcript();
        QCOMPARE(t->data(t->index(0, 0), TranscriptModel::TextRole).toString(),
                 QString("/pdf fill the tax form"));
    }

    void mentionsAttachFiles()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        {
            QFile f(env.projectDir + "/notes.md");
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("alpha\nbeta\n");
        }
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(QUrl::fromLocalFile(env.projectDir).toString());
        QVERIFY(sm.send("Summarise @notes.md:2, and @missing.txt"));
        const QString sid = sm.currentSessionId();
        QVERIFY(waitIdle(sm));

        // Sent: the typed text, then the file range; internal keys stripped.
        const QJsonObject body = QJsonDocument::fromJson(env.server.requests()[0].body).object();
        const QJsonArray content = body["messages"].toArray()[0].toObject()["content"].toArray();
        QCOMPARE(content.size(), 2);
        QCOMPARE(content[0].toObject()["text"].toString(),
                 QStringLiteral("Summarise @notes.md:2, and @missing.txt"));
        QCOMPARE(content[1].toObject()["text"].toString(),
                 QStringLiteral("<file path=\"notes.md\" lines=\"2-2\">\nbeta\n</file>"));
        QVERIFY(!content[1].toObject().contains("skyrix_mention"));

        // The transcript shows the text and the chip, also after a reload.
        const auto meta = [](QAbstractItemModel *t) {
            return t->data(t->index(0, 0), TranscriptModel::MetaRole).toString();
        };
        QCOMPARE(meta(sm.transcript()), QStringLiteral("notes.md\t2-2\tfile\t"));
        SessionManager sm2(env.db.connectionName(), &env.registry, &env.stats);
        sm2.openSession(sid);
        QCOMPARE(sm2.transcript()
                     ->data(sm2.transcript()->index(0, 0), TranscriptModel::TextRole)
                     .toString(),
                 QStringLiteral("Summarise @notes.md:2, and @missing.txt"));
        QCOMPARE(meta(sm2.transcript()), QStringLiteral("notes.md\t2-2\tfile\t"));
    }

    void recordsCostWhenProviderReportsPrices()
    {
        Env env;
        ModelInfo m;
        m.id = "claude-opus-5-5";
        m.provider = "anthropic";
        m.pricingKnown = true;
        m.pricing = {2.0, 10.0, 0, 0}; // USD per million tokens
        env.registry.provider("anthropic")->setModels({m});
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("hi"));
        QVERIFY(waitIdle(sm));
        const UsageTotals tot =
            UsageStore(env.db.connectionName()).totals(QDateTime::fromMSecsSinceEpoch(0));
        QVERIFY(tot.costComplete);
        QVERIFY(qAbs(tot.costUsd - (50 * 2.0 + 12 * 10.0) / 1e6) < 1e-12);
    }

    // Anthropic SSE for one assistant turn that calls `name` with `input`.
    static FakeHttpServer::Response toolTurn(const QString &id, const QString &name,
                                             const QJsonObject &input)
    {
        auto ev = [](const char *type, const QJsonObject &data) {
            return QByteArray("event: ") + type +
                   "\ndata: " + QJsonDocument(data).toJson(QJsonDocument::Compact) + "\n\n";
        };
        QByteArray b;
        b +=
            ev("message_start",
               {{"type", "message_start"},
                {"message",
                 QJsonObject{{"id", "msg_t"},
                             {"type", "message"},
                             {"role", "assistant"},
                             {"model", "claude-opus-5-5"},
                             {"content", QJsonArray()},
                             {"usage", QJsonObject{{"input_tokens", 10}, {"output_tokens", 1}}}}}});
        b += ev("content_block_start", {{"type", "content_block_start"},
                                        {"index", 0},
                                        {"content_block", QJsonObject{{"type", "tool_use"},
                                                                      {"id", id},
                                                                      {"name", name},
                                                                      {"input", QJsonObject()}}}});
        b += ev(
            "content_block_delta",
            {{"type", "content_block_delta"},
             {"index", 0},
             {"delta", QJsonObject{{"type", "input_json_delta"},
                                   {"partial_json", QString::fromUtf8(QJsonDocument(input).toJson(
                                                        QJsonDocument::Compact))}}}});
        b += ev("content_block_stop", {{"type", "content_block_stop"}, {"index", 0}});
        b += ev("message_delta", {{"type", "message_delta"},
                                  {"delta", QJsonObject{{"stop_reason", "tool_use"}}},
                                  {"usage", QJsonObject{{"output_tokens", 5}}}});
        b += ev("message_stop", {{"type", "message_stop"}});
        return {200, {{"Content-Type", "text/event-stream"}}, b};
    }
    static QJsonObject lastRequest(const FakeHttpServer &server)
    {
        return QJsonDocument::fromJson(server.requests().last().body).object();
    }

    void planModeWaitsForApprovalThenBuilds()
    {
        Env env;
        // The model hands in a plan: submit_plan {"plan": "src/main.cpp"}.
        FakeHttpServer::Response planTurn = sse("anthropic_tool_turn.sse");
        planTurn.body.replace("\"read_file\"", "\"submit_plan\"")
            .replace("\\\"path\\\"", "\\\"plan\\\"");
        env.server.enqueue(planTurn);
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        sm.setPermission("plan");
        QSignalSpy plans(&sm, &SessionManager::planChanged);
        QVERIFY(sm.send("plan the refactor"));
        QTRY_VERIFY(!sm.planRequest().isEmpty());
        QCOMPARE(sm.planRequest()["plan"].toString(), QString("src/main.cpp"));
        QVERIFY(sm.running()); // the turn waits
        QCOMPARE(env.server.requests().size(), 1);
        QStringList tools;
        for (const auto &t :
             QJsonDocument::fromJson(env.server.requests()[0].body).object()["tools"].toArray())
            tools << t.toObject()["name"].toString();
        QVERIFY(tools.contains("submit_plan"));
        QVERIFY(!tools.contains("write_file"));

        sm.approvePlan("auto");
        QVERIFY(waitIdle(sm));
        QVERIFY(sm.planRequest().isEmpty());
        QCOMPARE(sm.permission(), QString("auto")); // builds in the chosen mode
        QCOMPARE(env.server.requests().size(), 2);
        const QJsonArray msgs =
            QJsonDocument::fromJson(env.server.requests()[1].body).object()["messages"].toArray();
        const QString result = QJsonDocument(msgs.last().toObject()).toJson();
        QVERIFY2(result.contains("approved the plan"), qPrintable(result.left(300)));
        QVERIFY(plans.count() >= 2);
    }

    void agentNamesTheSessionOnItsFirstTurn()
    {
        Env env;
        env.server.enqueue(
            toolTurn("toolu_t", "session_title", {{"title", "„Fix login redirect loop.”"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("the login page keeps redirecting to itself, can you look?"));
        QVERIFY(waitIdle(sm));
        auto offered = [&](int i) {
            const QJsonObject body =
                QJsonDocument::fromJson(env.server.requests()[i].body).object();
            bool tool = false;
            for (const auto &t : body["tools"].toArray())
                tool = tool || t.toObject()["name"].toString() == QLatin1String("session_title");
            return std::pair{tool, QString::fromUtf8(env.server.requests()[i].body)
                                       .contains(QLatin1String("call session_title once"))};
        };
        QCOMPARE(env.server.requests().size(), 2);
        QCOMPARE(offered(0), std::pair(true, true));  // asked to name it before answering
        QCOMPARE(offered(1), std::pair(true, false)); // the call stays valid, no more asking
        SessionStore store(env.db.connectionName());
        QCOMPARE(store.session(sm.currentSessionId())->title, QString("Fix login redirect loop"));

        // Later turns neither offer nor ask.
        QVERIFY(sm.send("thanks"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(offered(2), std::pair(false, false));
        QCOMPARE(store.session(sm.currentSessionId())->title, QString("Fix login redirect loop"));
    }

    void subagentRunsAndReportsBack()
    {
        Env env;
        // Main agent: agent {explore}; the subagent answers; the main agent finishes.
        env.server.enqueue(toolTurn("toolu_a", "agent",
                                    {{"agent", "explore"},
                                     {"description", "Find main"},
                                     {"prompt", "Where is main()? Answer with the path."}}));
        env.server.enqueue(sse("anthropic_text_turn.sse")); // the subagent: "Hello there."
        env.server.enqueue(sse("anthropic_text_turn.sse")); // the main agent again
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("find main"));
        QVERIFY(QTest::qWaitFor([&] { return env.server.requests().size() >= 3 && !sm.running(); },
                                10000));
        const auto body = [&](int i) {
            return QJsonDocument::fromJson(env.server.requests()[i].body).object();
        };
        auto toolNames = [](const QJsonObject &req) {
            QStringList out;
            for (const auto &t : req["tools"].toArray())
                out << t.toObject()["name"].toString();
            return out;
        };
        // The main agent knows its agents; the subagent gets its role and only its tools.
        QVERIFY(toolNames(body(0)).contains("agent"));
        QVERIFY(QJsonDocument(body(0)).toJson().contains("- explore: "));
        QStringList sub = toolNames(body(1));
        sub.sort();
        QCOMPARE(sub, QStringList({"glob", "grep", "list_dir", "read_file"}));
        QVERIFY(QJsonDocument(body(1)).toJson().contains("You are a subagent"));
        QVERIFY(!QJsonDocument(body(1)).toJson().contains("- explore: ")); // no nesting
        QVERIFY(QJsonDocument(body(1)["messages"].toArray()).toJson().contains("Where is main()?"));
        // Its report is the tool's result for the main agent.
        const QJsonArray msgs = body(2)["messages"].toArray();
        const QString result = QJsonDocument(msgs.last().toObject()).toJson();
        QVERIFY2(result.contains("Hello there."), qPrintable(result.left(300)));
        // The subagent's session hangs under the main one, hidden from the sidebar.
        SessionStore store(env.db.connectionName());
        QCOMPARE(store.sessions(store.projects().first().id).size(), 1);
        QVERIFY(!store.childSession(sm.currentSessionId())); // not a side chat

        // Its row leads to it: watched, the user sees its conversation; the session stays.
        const QString sid = sm.currentSessionId();
        auto agentLink = [](QAbstractItemModel *t) {
            for (int r = 0; r < t->rowCount(); ++r) {
                const QString link = t->data(t->index(r, 0), TranscriptModel::LinkRole).toString();
                if (!link.isEmpty())
                    return link;
            }
            return QString();
        };
        const QString child = agentLink(sm.transcript());
        QCOMPARE(store.agentSessions(sid).size(), 1);
        QCOMPARE(child, store.agentSessions(sid).first().id);
        QSignalSpy watched(&sm, &SessionManager::watchedAgentChanged);
        QVERIFY(sm.agentAction(child, "open"));
        QCOMPARE(sm.currentSessionId(), sid);
        QCOMPARE(watched.size(), 1);
        QCOMPARE(sm.watchedAgent()["title"].toString(), QStringLiteral("Find main"));
        QCOMPARE(sm.watchedAgent()["state"].toString(), QStringLiteral("done"));
        QAbstractItemModel *w = sm.watchedTranscript();
        QVERIFY(w->rowCount() >= 2);
        QVERIFY(w->data(w->index(0, 0), TranscriptModel::TextRole)
                    .toString()
                    .contains("Where is main()?"));
        auto promptRows = [](QAbstractItemModel *t) {
            int n = 0;
            for (int r = 0; r < t->rowCount(); ++r)
                n += t->data(t->index(r, 0), TranscriptModel::TextRole)
                         .toString()
                         .contains("Where is main()?");
            return n;
        };
        QCOMPARE(promptRows(w), 1);   // its task once, not twice
        QVERIFY(!sm.watchAgent(sid)); // only a subagent of this session
        QVERIFY(sm.watchAgent({}));
        QVERIFY(sm.watchedAgent().isEmpty());

        // From the history (after a restart) the row still leads to it.
        SessionManager again(env.db.connectionName(), &env.registry, &env.stats);
        again.openSession(sid);
        QCOMPARE(agentLink(again.transcript()), child);
        QVERIFY(again.watchAgent(child));
        QCOMPARE(again.watchedAgent()["title"].toString(), QStringLiteral("Find main"));
        QCOMPARE(promptRows(again.watchedTranscript()), 1);
        again.newSession(store.projects().first().id); // another session ends watching
        QVERIFY(again.watchedAgent().isEmpty());
    }

    void projectInfoKeepsGitFieldsBetweenRefreshes()
    {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("git is not installed");
        Env env;
        QDir().mkpath(env.projectDir);
        auto git = [&](const QStringList &args) {
            QProcess p;
            p.setWorkingDirectory(env.projectDir);
            p.start("git", args);
            p.waitForFinished(30000);
        };
        git({"init", "-q", "-b", "main"});
        QFile f(env.projectDir + "/a.txt");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("one\ntwo\n");
        f.close();
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.addProject(env.projectDir);
        sm.refreshProjectInfo();
        QTRY_VERIFY_WITH_TIMEOUT(sm.projectInfo().value("isRepo").toBool(), 10000);
        const QString branch = sm.projectInfo()["branch"].toString(); // Env's HEAD
        QVERIFY(!branch.isEmpty());
        QCOMPARE(sm.projectInfo()["added"].toInt(), 2); // the new file's lines
        // Later refreshes never show the panel without its git fields (no flicker), and
        // nothing is announced when nothing changed.
        QList<QVariantMap> seen;
        connect(&sm, &SessionManager::projectInfoChanged, &sm,
                [&] { seen.append(sm.projectInfo()); });
        sm.refreshProjectInfo();
        QTest::qWait(1500);
        sm.refreshProjectInfo();
        QTest::qWait(1500);
        for (const QVariantMap &m : seen)
            QVERIFY(m.contains("isRepo") && m.value("branch").toString() == branch);
        QVERIFY(seen.isEmpty());
    }

    void projectHookBlocksAToolOnceApproved()
    {
        Env env;
        QDir().mkpath(env.projectDir + "/.skyrix");
        QDir().mkpath(env.projectDir + "/src");
        QFile src(env.projectDir + "/src/main.cpp");
        QVERIFY(src.open(QIODevice::WriteOnly));
        src.write("int main() {}\n");
        src.close();
        // A PreToolUse hook for Read that blocks with a reason (exit code 2, reason on stderr).
#ifdef Q_OS_WIN
        const QString command = "[Console]::Error.WriteLine('no reading here'); exit 2";
#else
        const QString command = "echo 'no reading here' >&2; exit 2";
#endif
        QJsonObject hook{{"type", "command"}, {"command", command}};
        QJsonObject settings{
            {"hooks",
             QJsonObject{{"PreToolUse", QJsonArray{QJsonObject{{"matcher", "Read"},
                                                               {"hooks", QJsonArray{hook}}}}}}}};
        QFile f(env.projectDir + "/.skyrix/settings.json");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(settings).toJson());
        f.close();

        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        // Not approved: it waits, and does not run.
        QVERIFY(sm.hooks()["pending"].toBool());
        env.server.enqueue(sse("anthropic_tool_turn.sse")); // read_file src/main.cpp
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QVERIFY(sm.send("read it"));
        QVERIFY(waitIdle(sm));
        QVERIFY(QString::fromUtf8(env.server.requests()[1].body).contains("int main"));

        // Approved: the read is blocked with the hook's reason.
        sm.approveHooks();
        QVERIFY(sm.hooks()["approved"].toBool());
        env.server.enqueue(sse("anthropic_tool_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QVERIFY(sm.send("read it again"));
        QVERIFY(QTest::qWaitFor([&] { return env.server.requests().size() >= 4 && !sm.running(); },
                                20000));
        const QJsonArray msgs = lastRequest(env.server)["messages"].toArray();
        const QString result = QJsonDocument(msgs.last().toObject()).toJson();
        QVERIFY2(result.contains("Blocked by a hook: no reading here"),
                 qPrintable(result.left(400)));
        QVERIFY(!result.contains("int main"));
    }

    void stoppingTheMainAgentStopsItsSubagents()
    {
        Env env;
        // The main agent delegates; the subagent wants a shell command (waits for approval).
        env.server.enqueue(toolTurn("toolu_s", "agent",
                                    {{"description", "Build it"}, {"prompt", "Run the build."}}));
        env.server.enqueue(toolTurn("toolu_c", "shell", {{"command", "cmake --build ."}}));
        env.server.enqueue(sse("anthropic_text_turn.sse")); // must never be asked for
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        sm.setPermission("ask");
        QVERIFY(sm.send("build it"));
        // The subagent's approval shows in the main session.
        QTRY_VERIFY_WITH_TIMEOUT(!sm.permissionRequest().isEmpty(), 10000);
        QCOMPARE(sm.permissionRequest()["agent"].toString(), QStringLiteral("general-purpose"));
        QCOMPARE(env.server.requests().size(), 2);
        sm.stop();
        QVERIFY(waitIdle(sm));
        QTest::qWait(500); // anything scheduled after the stop would run now
        QCOMPARE(env.server.requests().size(), 2); // no new turn for anyone
        QVERIFY(!sm.running());
        const QVariantList agents = sm.agents();
        QCOMPARE(agents.size(), 1);
        QCOMPARE(agents.first().toMap()["state"].toString(), QStringLiteral("stopped"));
    }

    void backgroundSubagentReportsAsMessage()
    {
        Env env;
        env.server.enqueue(toolTurn("toolu_b", "agent",
                                    {{"description", "Look around"},
                                     {"prompt", "Summarise the project."},
                                     {"background", true}}));
        // The main agent goes on, the subagent answers, then the main agent reads the report
        // (all plain text turns: their order does not matter).
        for (int i = 0; i < 3; ++i)
            env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("look around in the background"));
        QVERIFY(QTest::qWaitFor([&] { return env.server.requests().size() >= 4 && !sm.running(); },
                                10000));
        // The tool answered at once with the handle.
        const QString all = QString::fromUtf8(env.server.requests()[1].body) +
                            QString::fromUtf8(env.server.requests()[2].body);
        QVERIFY2(all.contains("Started subagent a1"), qPrintable(all.left(400)));
        // The report came back as a message to the main agent.
        const QString last = QString::fromUtf8(env.server.requests()[3].body);
        QVERIFY2(last.contains("Subagent a1") && last.contains("Hello there."),
                 qPrintable(last.right(400)));
        const QVariantList agents = sm.agents();
        QCOMPARE(agents.size(), 1);
        const QVariantMap a = agents.first().toMap();
        QCOMPARE(a["handle"].toString(), QStringLiteral("a1"));
        QCOMPARE(a["state"].toString(), QStringLiteral("done"));
        QCOMPARE(a["report"].toString(), QStringLiteral("Hello there."));
        // The user renames it; stopping an ended one is refused.
        QVERIFY(sm.agentAction(a["id"].toString(), "rename", "Project tour"));
        QCOMPARE(sm.agents().first().toMap()["title"].toString(), QStringLiteral("Project tour"));
        QVERIFY(!sm.agentAction(a["id"].toString(), "stop"));
    }

    // A subagent's first request (its task alone) gets `reply`; the main agent's go in order.
    static void routeSubagent(FakeHttpServer &server, const FakeHttpServer::Response &reply)
    {
        server.route =
            [reply](const FakeHttpServer::Request &r) -> std::optional<FakeHttpServer::Response> {
            const QJsonArray msgs = QJsonDocument::fromJson(r.body).object()["messages"].toArray();
            if (msgs.size() == 1 && QJsonDocument(msgs).toJson().contains("SUBTASK"))
                return reply;
            return std::nullopt;
        };
    }

    // A background subagent that ends while the main agent works: its report comes with the
    // main agent's next tool results (no queue, no extra turn), and stays in the history.
    void backgroundReportComesWithToolResults()
    {
        Env env;
        routeSubagent(env.server, sse("anthropic_text_turn.sse"));
        env.server.enqueue(toolTurn("toolu_b", "agent",
                                    {{"description", "Look around"},
                                     {"prompt", "SUBTASK: summarise the project."},
                                     {"background", true}}));
        env.server.enqueue(toolTurn("toolu_s", "shell", {{"command", "echo hi"}})); // asks
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("look around in the background"));
        const QString sid = sm.currentSessionId();
        QTRY_VERIFY_WITH_TIMEOUT(!sm.permissionRequest().isEmpty(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(sm.agents().value(0).toMap()["state"].toString(),
                                  QStringLiteral("done"), 5000);
        QVERIFY(sm.queue().isEmpty()); // never the user's queue
        sm.approve("once");
        QVERIFY(waitIdle(sm));
        QTest::qWait(200);                         // no extra turn for the report
        QCOMPARE(env.server.requests().size(), 4); // main ×3, subagent ×1

        // With the shell's result, in the same message.
        const QJsonArray sent = lastRequest(env.server)["messages"].toArray();
        const QJsonArray results = sent.last().toObject()["content"].toArray();
        QCOMPARE(results[0].toObject()["type"].toString(), QStringLiteral("tool_result"));
        QCOMPARE(results.last().toObject()["type"].toString(), QStringLiteral("text"));
        const QString report = results.last().toObject()["text"].toString();
        QVERIFY2(report.startsWith("Subagent a1 (general-purpose, \"Look around\") finished:") &&
                     report.endsWith("Hello there."),
                 qPrintable(report));
        QVERIFY(!results.last().toObject().contains("skyrix_relay"));

        // Its row in the chat, live and reopened, inside the turn.
        auto rows = [](QAbstractItemModel *t) {
            QStringList kinds;
            for (int r = 0; r < t->rowCount(); ++r) {
                const QModelIndex i = t->index(r, 0);
                kinds << t->data(i, TranscriptModel::KindRole).toString() +
                             (t->data(i, TranscriptModel::IconRole).toString() == "agent"
                                  ? QStringLiteral(":agent")
                                  : QString());
            }
            return kinds;
        };
        QVERIFY(rows(sm.transcript()).contains("relay:agent"));
        SessionManager again(env.db.connectionName(), &env.registry, &env.stats);
        again.openSession(sid);
        const QStringList reopened = rows(again.transcript());
        QCOMPARE(reopened.count("relay:agent"), 1);
        QCOMPARE(reopened.count("user"), 1); // the report did not start a turn of its own
    }

    // agent_control wait: the report is the result the moment the subagent ends.
    void waitingForASubagentReturnsItsReport()
    {
        Env env;
        routeSubagent(env.server, sse("anthropic_text_turn.sse"));
        env.server.enqueue(toolTurn("toolu_b", "agent",
                                    {{"description", "Look around"},
                                     {"prompt", "SUBTASK: summarise the project."},
                                     {"background", true}}));
        env.server.enqueue(toolTurn("toolu_w", "agent_control", {{"action", "wait"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("look around, then wait"));
        QVERIFY(waitIdle(sm));
        QTest::qWait(200);
        QCOMPARE(env.server.requests().size(), 4);
        QVERIFY(sm.queue().isEmpty());
        const QJsonArray sent = lastRequest(env.server)["messages"].toArray();
        const QJsonArray last = sent.last().toObject()["content"].toArray();
        QCOMPARE(last.size(), 1); // the report is the wait's result, not given twice
        const QJsonObject result = last[0].toObject();
        QCOMPARE(result["tool_use_id"].toString(), QStringLiteral("toolu_w"));
        const QString text = result["content"].toString();
        QVERIFY2(text.contains("Subagent a1") && text.contains("Hello there."), qPrintable(text));
    }

    void toolLoopRunsAndContinues()
    {
        Env env;
        QDir().mkpath(env.projectDir + "/src");
        QFile f(env.projectDir + "/src/main.cpp");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("int main() {}\n");
        f.close();
        env.server.enqueue(sse("anthropic_tool_turn.sse")); // read_file src/main.cpp
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("read it"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.server.requests().size(), 2);
        QCOMPARE(QJsonDocument::fromJson(env.server.requests()[0].body)
                     .object()["tools"]
                     .toArray()
                     .size(),
                 24); // + multi_edit, notebook_edit, shell_output, shell_kill, todo, agent,
                      // agent_control, 6 git, session_title (first turn)

        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sm.currentSessionId());
        QCOMPARE(msgs.size(), 4); // user, assistant(tool_use), user(tool_result), assistant
        const QJsonObject result = msgs[2].content[0].toObject();
        QCOMPARE(result["type"].toString(), QStringLiteral("tool_result"));
        QCOMPARE(result["tool_use_id"].toString(), QStringLiteral("toolu_01"));
        QVERIFY(result["content"].toString().contains("int main"));
        QVERIFY(!result["is_error"].toBool());

        // Sent back without Skyrix-only keys.
        const QJsonArray sent = lastRequest(env.server)["messages"].toArray();
        const QJsonObject sentResult = sent[2].toObject()["content"].toArray()[0].toObject();
        QCOMPARE(sentResult["tool_use_id"].toString(), QStringLiteral("toolu_01"));
        QVERIFY(!sentResult.contains("skyrix_meta"));

        auto *t = sm.transcript();
        bool sawTool = false;
        for (int r = 0; r < t->rowCount(); ++r)
            if (t->data(t->index(r, 0), TranscriptModel::KindRole).toString() == "tool") {
                sawTool = true;
                QCOMPARE(t->data(t->index(r, 0), TranscriptModel::TitleRole).toString(),
                         QStringLiteral("src/main.cpp"));
                QCOMPARE(t->data(t->index(r, 0), TranscriptModel::MetaRole).toString(),
                         QStringLiteral("1 line"));
            }
        QVERIFY(sawTool);

        // Reopened from storage, the tool row keeps its status.
        SessionManager sm2(env.db.connectionName(), &env.registry, &env.stats);
        sm2.openSession(sm.currentSessionId());
        auto *t2 = sm2.transcript();
        bool restored = false;
        for (int r = 0; r < t2->rowCount(); ++r)
            restored = restored ||
                       t2->data(t2->index(r, 0), TranscriptModel::MetaRole).toString() == "1 line";
        QVERIFY(restored);
    }

    void approvalDenyAndAllow()
    {
        Env env;
        env.server.enqueue(toolTurn("toolu_a", "shell", {{"command", "echo hi"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("run it"));
        QTRY_VERIFY_WITH_TIMEOUT(!sm.permissionRequest().isEmpty(), 5000);
        QVERIFY(sm.running());
        QCOMPARE(sm.permissionRequest()["kind"].toString(), QStringLiteral("execute"));
        QCOMPARE(sm.permissionRequest()["title"].toString(), QStringLiteral("echo hi"));
        sm.deny();
        QVERIFY(sm.permissionRequest().isEmpty());
        QVERIFY(waitIdle(sm));
        SessionStore store(env.db.connectionName());
        QList<MessageRecord> msgs = store.messages(sm.currentSessionId());
        QCOMPARE(msgs.size(), 4);
        QVERIFY(msgs[2].content[0].toObject()["is_error"].toBool());
        QVERIFY(msgs[2].content[0].toObject()["content"].toString().contains("denied"));

        // Allow for the session: the file is written, the same tool runs without asking next time.
        env.server.enqueue(
            toolTurn("toolu_b", "write_file", {{"path", "out.txt"}, {"content", "x\n"}}));
        env.server.enqueue(
            toolTurn("toolu_c", "write_file", {{"path", "out2.txt"}, {"content", "y\n"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QVERIFY(sm.send("write"));
        QTRY_VERIFY_WITH_TIMEOUT(!sm.permissionRequest().isEmpty(), 5000);
        QCOMPARE(sm.permissionRequest()["kind"].toString(), QStringLiteral("edit"));
        QVERIFY(sm.permissionRequest()["preview"].toString().contains("+ x"));
        sm.approve("session");
        QVERIFY(waitIdle(sm));
        QVERIFY(QFile::exists(env.projectDir + "/out.txt"));
        QVERIFY(QFile::exists(env.projectDir + "/out2.txt")); // no second prompt
        QCOMPARE(store.messages(sm.currentSessionId()).size(), 10);

        // The edits carry their code for the transcript, live and reopened; it is never sent.
        auto patches = [](const QAbstractItemModel *t) {
            QStringList lines;
            for (int r = 0; r < t->rowCount(); ++r)
                for (const auto &h : QJsonArray::fromVariantList(
                         t->data(t->index(r, 0), TranscriptModel::PatchRole).toList()))
                    for (const auto &l : h.toObject()["lines"].toArray())
                        lines << l.toString();
            return lines;
        };
        QCOMPARE(patches(sm.transcript()), (QStringList{"+x", "+y"}));
        QVERIFY(!env.server.requests().last().body.contains("skyrix_patch"));
        SessionManager sm2(env.db.connectionName(), &env.registry, &env.stats);
        sm2.openSession(sm.currentSessionId());
        QCOMPARE(patches(sm2.transcript()), (QStringList{"+x", "+y"}));
    }

    void mcpToolsJoinTheLoop()
    {
        // test_mcp, built next to this test, doubles as a stdio MCP server.
        QTemporaryDir cfg;
        QFile f(cfg.filePath("mcp.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(
            QJsonDocument(
                QJsonObject{
                    {"mcpServers",
                     QJsonObject{
                         {"demo", QJsonObject{{"command", QCoreApplication::applicationDirPath() +
                                                              "/test_mcp"},
                                              {"args", QJsonArray{"--mcp-demo-server"}}}}}}})
                .toJson());
        f.close();
        Env env;
        McpHost host(nullptr, cfg.filePath("mcp.json"), {}, {});
        env.server.enqueue(toolTurn("toolu_m", "mcp__demo__echo", {{"text", "from mcp"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        sm.setMcpHost(&host); // starts the servers of the open project
        const QString root = QDir::cleanPath(env.projectDir);
        QTRY_COMPARE_WITH_TIMEOUT(host.specs(root).size(), 3, 15000);

        QVERIFY(sm.send("echo it"));
        QTRY_VERIFY_WITH_TIMEOUT(!sm.permissionRequest().isEmpty(), 5000);
        QCOMPARE(sm.permissionRequest()["kind"].toString(), QStringLiteral("execute"));
        QCOMPARE(sm.permissionRequest()["title"].toString(), QStringLiteral("demo · echo"));
        sm.approve("once");
        QVERIFY(waitIdle(sm));

        bool offered = false;
        for (const auto &t :
             QJsonDocument::fromJson(env.server.requests()[0].body).object()["tools"].toArray())
            offered =
                offered || t.toObject()["name"].toString() == QLatin1String("mcp__demo__echo");
        QVERIFY(offered);
        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sm.currentSessionId());
        QCOMPARE(msgs.size(), 4);
        QCOMPARE(msgs[2].content[0].toObject()["content"].toString(), QStringLiteral("from mcp"));

        // Plan mode: MCP tools are not offered.
        sm.setPermission(QStringLiteral("plan"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QVERIFY(sm.send("plan it"));
        QVERIFY(waitIdle(sm));
        for (const auto &t : lastRequest(env.server)["tools"].toArray())
            QVERIFY(!t.toObject()["name"].toString().startsWith("mcp__"));
    }

    void askUserQuestion()
    {
        Env env;
        const QJsonObject ask{
            {"question", "Which database?"},
            {"options", QJsonArray{QJsonObject{{"label", "SQLite"},
                                               {"tag", "Recommended"},
                                               {"description", "Embedded, no server."}},
                                   QJsonObject{{"label", "Postgres"}}, "MySQL"}}};
        env.server.enqueue(toolTurn("toolu_q1", "ask_user", ask));
        env.server.enqueue(toolTurn("toolu_q2", "ask_user", ask));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        sm.setPermission("plan"); // asking is allowed even in plan mode
        QVERIFY(sm.send("set up storage"));
        QTRY_VERIFY_WITH_TIMEOUT(!sm.question().isEmpty(), 5000);
        QVERIFY(sm.permissionRequest().isEmpty()); // no approval needed
        const QVariantList opts = sm.question()["options"].toList();
        QCOMPARE(opts.size(), 3);
        QCOMPARE(opts[0].toMap()["key"].toString(), QStringLiteral("A"));
        QCOMPARE(opts[0].toMap()["tag"].toString(), QStringLiteral("Recommended"));
        QCOMPARE(opts[2].toMap()["label"].toString(), QStringLiteral("MySQL"));
        QVERIFY(sm.question()["allowCustom"].toBool());

        sm.answerQuestion(1);
        QTRY_VERIFY_WITH_TIMEOUT(
            !sm.question().isEmpty() && sm.question()["id"].toString() == "toolu_q2", 5000);
        sm.answerQuestion(-1, "  Use DuckDB  ");
        QVERIFY(waitIdle(sm));

        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sm.currentSessionId());
        QCOMPARE(msgs.size(), 6);
        QCOMPARE(msgs[2].content[0].toObject()["content"].toString(),
                 QStringLiteral("The user chose B: Postgres"));
        QVERIFY(msgs[4].content[0].toObject()["content"].toString().contains("Use DuckDB"));
    }

    void changesUndoAndRewind()
    {
        Env env;
        QFile f(env.projectDir + "/app.txt");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("one\ntwo\nthree\n");
        f.close();
        env.server.enqueue(
            toolTurn("toolu_e", "edit_file",
                     {{"path", "app.txt"}, {"old_string", "two"}, {"new_string", "TWO"}}));
        env.server.enqueue(
            toolTurn("toolu_w", "write_file", {{"path", "made.txt"}, {"content", "x\n"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        sm.setPermission("auto");
        QVERIFY(sm.send("change things"));
        QVERIFY(waitIdle(sm));
        auto readFile = [&](const QString &rel) {
            QFile r(env.projectDir + "/" + rel);
            r.open(QIODevice::ReadOnly);
            return r.readAll();
        };
        QCOMPARE(readFile("app.txt"), QByteArray("one\nTWO\nthree\n"));

        // A "changes" card closes the turn; its title is the turn (user message seq = 1).
        auto *t = sm.transcript();
        QCOMPARE(t->data(t->index(t->rowCount() - 1, 0), TranscriptModel::KindRole).toString(),
                 QStringLiteral("changes"));
        QCOMPARE(t->data(t->index(t->rowCount() - 1, 0), TranscriptModel::TitleRole).toString(),
                 QStringLiteral("1"));
        QVariantList changes = sm.turnChanges(1);
        QCOMPARE(changes.size(), 2);
        const QVariantMap app = changes[0].toMap();
        QCOMPARE(app["name"].toString(), QStringLiteral("app.txt"));
        QCOMPARE(app["added"].toInt(), 1);
        QVERIFY(!changes[1].toMap()["existed"].toBool());

        // Undo one hunk of app.txt, then the created file.
        QVERIFY(sm.revertHunk(1, app["path"].toString(), 0));
        QCOMPARE(readFile("app.txt"), QByteArray("one\ntwo\nthree\n"));
        QVERIFY(sm.revertFile(1, changes[1].toMap()["path"].toString()));
        QVERIFY(!QFile::exists(env.projectDir + "/made.txt"));
        QCOMPARE(sm.turnChanges(1).size(), 0);

        // Second turn changes app.txt again; rewinding to its message restores the file
        // and drops that part of the conversation.
        env.server.enqueue(
            toolTurn("toolu_e2", "edit_file",
                     {{"path", "app.txt"}, {"old_string", "one"}, {"new_string", "1"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QVERIFY(sm.send("again"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(readFile("app.txt"), QByteArray("1\ntwo\nthree\n"));
        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> before = store.messages(sm.currentSessionId());
        int secondSeq = 0;
        for (const MessageRecord &m : before)
            if (m.role == "user" && m.content[0].toObject()["type"].toString() == "text")
                secondSeq = m.seq;
        QCOMPARE(sm.rewind(secondSeq).value("text").toString(), QStringLiteral("again"));
        QCOMPARE(readFile("app.txt"), QByteArray("one\ntwo\nthree\n"));
        QCOMPARE(store.messages(sm.currentSessionId()).size(), secondSeq - 1);
        QVERIFY(!sm.running());
    }

    void todoListFollowsTheChatAndRewind()
    {
        Env env;
        const QJsonArray steps{QJsonObject{{"text", "Read"}}, QJsonObject{{"text", "Fix"}},
                               QJsonObject{{"text", "Test"}}};
        env.server.enqueue(toolTurn("toolu_t1", "todo", {{"action", "set"}, {"items", steps}}));
        env.server.enqueue(toolTurn("toolu_t2", "todo",
                                    {{"action", "update"}, {"id", 1}, {"status", "completed"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        sm.setPermission("plan"); // changes no files: allowed even in Plan mode
        QSignalSpy changed(&sm, &SessionManager::todosChanged);
        QVERIFY(sm.send("plan it"));
        QVERIFY(waitIdle(sm));
        QVERIFY(changed.size() >= 2);
        QVariantList todos = sm.todos();
        QCOMPARE(todos.size(), 3);
        QCOMPARE(todos[0].toMap()["status"].toString(), QStringLiteral("completed"));
        QCOMPARE(todos[1].toMap()["text"].toString(), QStringLiteral("Fix"));
        // The model got the whole list back.
        const QJsonArray sent = lastRequest(env.server)["messages"].toArray();
        const QString answer = sent[sent.size() - 1]
                                   .toObject()["content"]
                                   .toArray()[0]
                                   .toObject()["content"]
                                   .toString();
        QVERIFY2(answer.contains("1 of 3 done"), qPrintable(answer));

        // A second turn adds a step; rewinding to it brings the list back.
        env.server.enqueue(toolTurn("toolu_t3", "todo", {{"action", "add"}, {"text", "Docs"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QVERIFY(sm.send("one more"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(sm.todos().size(), 4);
        SessionStore store(env.db.connectionName());
        int secondSeq = 0;
        for (const MessageRecord &m : store.messages(sm.currentSessionId()))
            if (m.role == "user" && m.content[0].toObject()["type"].toString() == "text")
                secondSeq = m.seq;
        sm.rewind(secondSeq);
        QCOMPARE(sm.todos().size(), 3);

        // Reopened from storage: same list.
        SessionManager sm2(env.db.connectionName(), &env.registry, &env.stats);
        sm2.openSession(sm.currentSessionId());
        QCOMPARE(sm2.todos(), sm.todos());
    }

    void planModeBlocksEdits()
    {
        Env env;
        env.server.enqueue(
            toolTurn("toolu_p", "write_file", {{"path", "x.txt"}, {"content", "x"}}));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        sm.setPermission("plan");
        QVERIFY(sm.send("change it"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(QJsonDocument::fromJson(env.server.requests()[0].body)
                     .object()["tools"]
                     .toArray()
                     .size(),
                 16); // read tools, web, ask_user, shell_output, todo, submit_plan, agents, git
                      // reads, session_title
        QVERIFY(!QFile::exists(env.projectDir + "/x.txt"));
        SessionStore store(env.db.connectionName());
        QVERIFY(
            store.messages(sm.currentSessionId())[2].content[0].toObject()["is_error"].toBool());
    }

    void stopWhileAwaitingApprovalKeepsHistoryValid()
    {
        Env env;
        env.server.enqueue(toolTurn("toolu_s", "shell", {{"command", "echo hi"}}));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("run"));
        QTRY_VERIFY_WITH_TIMEOUT(!sm.permissionRequest().isEmpty(), 5000);
        sm.stop();
        QVERIFY(!sm.running());
        QVERIFY(sm.permissionRequest().isEmpty());
        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sm.currentSessionId());
        QCOMPARE(msgs.size(), 3);
        QCOMPARE(msgs[2].content[0].toObject()["tool_use_id"].toString(),
                 QStringLiteral("toolu_s"));

        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QVERIFY(sm.send("never mind"));
        QVERIFY(waitIdle(sm));
        const QJsonArray sent = lastRequest(env.server)["messages"].toArray();
        QCOMPARE(sent.size(), 3); // user, assistant(tool_use), user(tool_result + text)
        const QJsonArray last = sent[2].toObject()["content"].toArray();
        QCOMPARE(last[0].toObject()["type"].toString(), QStringLiteral("tool_result"));
        QCOMPARE(last[1].toObject()["text"].toString(), QStringLiteral("never mind"));
    }

    void cliSourceRunsOwnTools()
    {
        // A model source that runs its own tools (like Claude Code): Skyrix sends none,
        // shows the calls it reports once each, and restores them from storage.
        struct CliStream : ProviderStream {
            using ProviderStream::ProviderStream;
            void cancel() override {}
        };
        struct CliProvider : IProvider {
            ChatRequest last;
            QString id() const override { return "cli-test"; }
            QString displayName() const override { return "CLI"; }
            QList<ModelInfo> models() const override
            {
                ModelInfo m;
                m.id = "sub:test:a";
                m.provider = "cli-test";
                return {m};
            }
            bool isConfigured() const override { return true; }
            void setApiKey(const QString &) override {}
            void setModels(QList<ModelInfo>) override {}
            void setBaseUrl(const QString &) override {}
            bool runsOwnTools() const override { return true; }
            void testConnection(std::function<void(bool, QString)> done) override
            {
                done(true, {});
            }
            ProviderStream *stream(const ChatRequest &r, QObject *parent) override
            {
                last = r;
                auto *s = new CliStream(parent);
                QTimer::singleShot(0, s, [s] {
                    AgentEvent tool;
                    tool.type = AgentEvent::Type::BlockStop;
                    tool.blockKind = "tool_use";
                    tool.toolId = "tu1";
                    tool.toolName = "Read";
                    tool.input = QJsonObject{{"file_path", "a.txt"}};
                    emit s->event(tool);
                    emit s->event(tool); // announced again by the final message
                    AgentEvent res;
                    res.type = AgentEvent::Type::ToolResult;
                    res.toolId = "tu1";
                    res.text = "hello";
                    emit s->event(res);
                    emit s->finished(
                        true,
                        QJsonArray{QJsonObject{{"type", "skyrix_tool"},
                                               {"id", "tu1"},
                                               {"name", "Read"},
                                               {"input", QJsonObject{{"file_path", "a.txt"}}},
                                               {"result", "hello"},
                                               {"is_error", false}},
                                   QJsonObject{{"type", "text"}, {"text", "ok"}}},
                        "end_turn");
                });
                return s;
            }
        };
        QTemporaryDir dir;
        Database db(dir.filePath("c.db"), "sessions-cli");
        ProviderRegistry registry;
        auto owned = std::make_unique<CliProvider>();
        CliProvider *cli = owned.get();
        registry.add(std::move(owned));
        StatsController stats(db.connectionName());
        QDir().mkpath(dir.filePath("proj"));
        SessionManager sm(db.connectionName(), &registry, &stats);
        sm.ensureModel();
        sm.addProject(dir.filePath("proj"));
        QVERIFY(sm.send("read a.txt"));
        QVERIFY(waitIdle(sm));
        QVERIFY(cli->last.tools.isEmpty());
        QCOMPARE(cli->last.sessionKey, sm.currentSessionId());
        QCOMPARE(cli->last.workingDirectory, QDir::cleanPath(dir.filePath("proj")));
        QVERIFY(!cli->last.permissionMode.isEmpty());

        auto toolRows = [](QAbstractItemModel *t) {
            QStringList out;
            for (int r = 0; r < t->rowCount(); ++r)
                if (t->data(t->index(r, 0), TranscriptModel::KindRole).toString() == "tool")
                    out << t->data(t->index(r, 0), TranscriptModel::LabelRole).toString() + " " +
                               t->data(t->index(r, 0), TranscriptModel::TitleRole).toString() +
                               "|" + t->data(t->index(r, 0), TranscriptModel::MetaRole).toString() +
                               "|" + t->data(t->index(r, 0), TranscriptModel::TextRole).toString();
            return out;
        };
        QCOMPARE(toolRows(sm.transcript()), QStringList({"Read a.txt||hello"}));
        SessionManager sm2(db.connectionName(), &registry, &stats);
        sm2.openSession(sm.currentSessionId());
        QCOMPARE(toolRows(sm2.transcript()), QStringList({"Read a.txt||hello"}));
        // Another provider gets the text of that turn, never the CLI's tool record.
        SessionStore store(db.connectionName());
        const QJsonArray h =
            SessionManager::buildHistory(store.messages(sm.currentSessionId()), "anthropic");
        QCOMPARE(h[1].toObject()["content"].toArray().size(), 1);
    }

    void backgroundWorkOutlivesTheNextMessage()
    {
        // The agent left a command running in the background (Claude Code). A message
        // written while it only waits for it goes at once to the same agent; one sent now
        // while it works stops the turn but not the command (never cancel()).
        struct Calls { // outlives the stream, which goes away with its turn
            int cancelled = 0;
            int yielded = 0;
        };
        struct BgStream : ProviderStream {
            using ProviderStream::ProviderStream;
            bool working = true; // false: answered, only waits for the command
            std::shared_ptr<Calls> calls = std::make_shared<Calls>();
            bool done = false;
            void cancel() override
            {
                ++calls->cancelled;
                finish(false);
            }
            bool keepsBackgroundWork() const override { return !done; }
            bool waitingForBackground() const override { return !done && !working; }
            void yieldTurn() override
            {
                ++calls->yielded;
                finish(!working);
            }
            void finish(bool ok)
            {
                if (done)
                    return;
                done = true;
                emit finished(ok,
                              ok ? QJsonArray{QJsonObject{{"type", "text"}, {"text", "started"}}}
                                 : QJsonArray(),
                              ok ? "end_turn" : "");
            }
        };
        struct BgProvider : IProvider {
            QList<ChatRequest> requests;
            QList<QPointer<BgStream>> streams;
            QString id() const override { return "cli-bg"; }
            QString displayName() const override { return "CLI"; }
            QList<ModelInfo> models() const override
            {
                ModelInfo m;
                m.id = "sub:bg:a";
                m.provider = "cli-bg";
                return {m};
            }
            bool isConfigured() const override { return true; }
            void setApiKey(const QString &) override {}
            void setModels(QList<ModelInfo>) override {}
            void setBaseUrl(const QString &) override {}
            bool runsOwnTools() const override { return true; }
            void testConnection(std::function<void(bool, QString)> done) override
            {
                done(true, {});
            }
            ProviderStream *stream(const ChatRequest &r, QObject *parent) override
            {
                requests << r;
                auto *s = new BgStream(parent);
                streams << s;
                return s;
            }
        };
        QTemporaryDir dir;
        Database db(dir.filePath("b.db"), "sessions-bg");
        ProviderRegistry registry;
        auto owned = std::make_unique<BgProvider>();
        BgProvider *cli = owned.get();
        registry.add(std::move(owned));
        StatsController stats(db.connectionName());
        QDir().mkpath(dir.filePath("proj"));
        SessionManager sm(db.connectionName(), &registry, &stats);
        sm.ensureModel();
        sm.addProject(dir.filePath("proj"));

        // 1. Waiting for the command: the next message goes now, the turn completes.
        QVERIFY(sm.send("build it in the background"));
        QTRY_COMPARE(cli->streams.size(), 1);
        BgStream *first = cli->streams[0];
        const auto firstCalls = first->calls;
        AgentEvent wait;
        wait.type = AgentEvent::Type::MessageStop;
        wait.stopReason = "background_wait";
        wait.text = "Build";
        first->working = false;
        emit first->event(wait);
        QVERIFY(sm.send("meanwhile, what is 2+2?"));
        QTRY_COMPARE(cli->streams.size(), 2);
        QCOMPARE(firstCalls->yielded, 1);
        QCOMPARE(firstCalls->cancelled, 0);
        QVERIFY(sm.queue().isEmpty());
        const QJsonArray history = cli->requests[1].messages;
        QCOMPARE(history.size(), 3); // the first message, its answer, the new one
        QCOMPARE(history[1].toObject()["role"].toString(), QStringLiteral("assistant"));

        // 2. Sent now while the agent works: its turn stops, the command does not.
        BgStream *second = cli->streams[1];
        const auto secondCalls = second->calls;
        QVERIFY(second->working);
        QVERIFY(sm.sendNow("stop, do this instead"));
        QCOMPARE(secondCalls->yielded, 1);
        QCOMPARE(secondCalls->cancelled, 0);
        QTRY_COMPARE(cli->streams.size(), 3);

        // 3. Stop ends everything, background work included.
        BgStream *third = cli->streams[2];
        const auto thirdCalls = third->calls;
        sm.stop();
        QCOMPARE(thirdCalls->cancelled, 1);
        QCOMPARE(thirdCalls->yielded, 0);
    }

    void backgroundWorkIsListedWithItsOutput()
    {
        // What Claude Code leaves running shows in the Info panel's list with the command
        // that started it; its output file is read live while the user watches it; it can
        // be stopped; Stop ends the rest.
        struct TaskStream : ProviderStream {
            using ProviderStream::ProviderStream;
            QStringList stops;
            void cancel() override { emit finished(false, {}, {}); }
            bool stopTask(const QString &id) override
            {
                stops << id;
                return true;
            }
        };
        struct TaskProvider : IProvider {
            QPointer<TaskStream> s;
            QString id() const override { return "cli-task"; }
            QString displayName() const override { return "CLI"; }
            QList<ModelInfo> models() const override
            {
                ModelInfo m;
                m.id = "sub:task:a";
                m.provider = "cli-task";
                return {m};
            }
            bool isConfigured() const override { return true; }
            void setApiKey(const QString &) override {}
            void setModels(QList<ModelInfo>) override {}
            void setBaseUrl(const QString &) override {}
            bool runsOwnTools() const override { return true; }
            void testConnection(std::function<void(bool, QString)> done) override
            {
                done(true, {});
            }
            ProviderStream *stream(const ChatRequest &, QObject *parent) override
            {
                s = new TaskStream(parent);
                return s;
            }
        };
        QTemporaryDir dir;
        Database db(dir.filePath("t.db"), "sessions-tasks");
        ProviderRegistry registry;
        auto owned = std::make_unique<TaskProvider>();
        TaskProvider *cli = owned.get();
        registry.add(std::move(owned));
        StatsController stats(db.connectionName());
        QDir().mkpath(dir.filePath("proj"));
        SessionManager sm(db.connectionName(), &registry, &stats);
        sm.ensureModel();
        sm.addProject(dir.filePath("proj"));
        QVERIFY(sm.send("build it"));
        QTRY_VERIFY(cli->s);
        TaskStream *s = cli->s;

        AgentEvent call;
        call.type = AgentEvent::Type::BlockStop;
        call.blockKind = "tool_use";
        call.toolId = "t1";
        call.toolName = "Bash";
        call.input = QJsonObject{{"command", "make all"}, {"run_in_background", true}};
        emit s->event(call);
        AgentEvent spawned;
        spawned.type = AgentEvent::Type::TaskSpawned;
        spawned.taskId = "b1";
        spawned.toolId = "t1";
        spawned.text = "Build everything";
        emit s->event(spawned);
        QFile log(dir.filePath("b1.output"));
        QVERIFY(log.open(QIODevice::WriteOnly));
        log.write("\x1b[32mcompiling\x1b[0m a.cpp\n");
        log.flush();
        AgentEvent file;
        file.type = AgentEvent::Type::TaskOutputFile;
        file.taskId = "b1";
        file.toolId = "t1";
        file.path = log.fileName();
        emit s->event(file);

        QVariantList list = sm.backgroundCommands();
        QCOMPARE(list.size(), 1);
        QVariantMap row = list[0].toMap();
        QCOMPARE(row["id"].toString(), QStringLiteral("cli:b1"));
        QCOMPARE(row["command"].toString(), QStringLiteral("make all"));
        QCOMPARE(row["detail"].toString(), QStringLiteral("Build everything"));
        QVERIFY(row["running"].toBool());
        QVERIFY(row["canStop"].toBool());
        QVERIFY(row["hasOutput"].toBool());

        sm.setWatchedBackground("cli:b1");
        QCOMPARE(sm.backgroundOutput(), QStringLiteral("compiling a.cpp")); // colours dropped
        log.write("linking\n");
        log.flush();
        QTRY_VERIFY(sm.backgroundOutput().contains("linking"));

        sm.stopBackground("cli:b1");
        QCOMPARE(s->stops, QStringList({"b1"}));
        AgentEvent ended;
        ended.type = AgentEvent::Type::TaskFinished;
        ended.taskId = "b1";
        ended.toolId = "t1";
        ended.isError = true;
        ended.text = "Background command \"Build everything\" was stopped";
        emit s->event(ended);
        row = sm.backgroundCommands()[0].toMap();
        QVERIFY(!row["running"].toBool());
        QVERIFY(row["stopped"].toBool());
        QVERIFY(!row["failed"].toBool());
        QCOMPARE(row["status"].toString(), QStringLiteral("stopped"));

        // A command as agents write them: into the project first, several lines, and the CLI's
        // description only the command again. One line without the `cd`, no repeated detail.
        call.toolId = "t3";
        call.input = QJsonObject{{"command", "cd \"/a b\" && ninja -C build\nctest"},
                                 {"run_in_background", true}};
        emit s->event(call);
        spawned.taskId = "b3";
        spawned.toolId = "t3";
        spawned.text = "cd \"/a b\" && ninja -C bu…";
        emit s->event(spawned);
        for (const QVariant &v : sm.backgroundCommands()) {
            if (v.toMap()["id"] != "cli:b3")
                continue;
            QCOMPARE(v.toMap()["command"].toString(), QStringLiteral("ninja -C build ctest"));
            QCOMPARE(v.toMap()["detail"].toString(), QString());
            QCOMPARE(v.toMap()["full"].toString(),
                     QStringLiteral("cd \"/a b\" && ninja -C build\nctest"));
        }
        spawned.toolId = "t1";

        // A command that ran into its time limit goes on in the background unannounced: only
        // its output file is told. It has its name all the same, and does not run forever
        // once the agent's process is gone.
        call.toolId = "t4";
        call.input = QJsonObject{{"command", "hf download model"}, {"description", "Get it"}};
        emit s->event(call);
        file.taskId = "b4";
        file.toolId = "t4";
        emit s->event(file);
        const auto find = [&sm](const QString &id) {
            for (const QVariant &v : sm.backgroundCommands())
                if (v.toMap()["id"] == id)
                    return v.toMap();
            return QVariantMap();
        };
        QCOMPARE(find("cli:b4")["command"].toString(), QStringLiteral("hf download model"));
        QCOMPARE(find("cli:b4")["detail"].toString(), QStringLiteral("Get it"));
        file.taskId = "b5";
        file.toolId = "unknown";
        emit s->event(file);
        QVERIFY(!find("cli:b5")["command"].toString().isEmpty());
        sm.agentProcessEnded(sm.currentSessionId());
        QVERIFY(!find("cli:b4")["running"].toBool());
        QCOMPARE(find("cli:b4")["status"].toString(), QStringLiteral("ended"));

        // Another one; Stop ends the agent and it.
        spawned.taskId = "b2";
        emit s->event(spawned);
        QVERIFY(sm.backgroundCommands()[0].toMap()["running"].toBool());
        sm.stop();
        for (const QVariant &v : sm.backgroundCommands())
            QVERIFY(!v.toMap()["running"].toBool());
        // Watching ends with the session.
        sm.newSession(sm.currentProjectId());
        QVERIFY(sm.watchedBackground().isEmpty());
    }

    void usageLimitContinuesOnAnotherAccount()
    {
        // The plan's limit runs out mid-turn: another account takes over and the turn goes
        // on from what was done, with no error and no Retry for the user.
        struct CliStream : ProviderStream {
            using ProviderStream::ProviderStream;
            void cancel() override {}
        };
        struct CliProvider : IProvider {
            QList<ChatRequest> requests;
            QString id() const override { return "cli-test"; }
            QString displayName() const override { return "CLI"; }
            QList<ModelInfo> models() const override
            {
                ModelInfo m;
                m.id = "sub:test:a";
                m.provider = "cli-test";
                return {m};
            }
            bool isConfigured() const override { return true; }
            void setApiKey(const QString &) override {}
            void setModels(QList<ModelInfo>) override {}
            void setBaseUrl(const QString &) override {}
            bool runsOwnTools() const override { return true; }
            void testConnection(std::function<void(bool, QString)> done) override
            {
                done(true, {});
            }
            ProviderStream *stream(const ChatRequest &r, QObject *parent) override
            {
                requests << r;
                auto *s = new CliStream(parent);
                const bool first = requests.size() == 1;
                QTimer::singleShot(0, s, [s, first] {
                    if (!first) {
                        emit s->finished(
                            true, QJsonArray{QJsonObject{{"type", "text"}, {"text", "done"}}},
                            "end_turn");
                        return;
                    }
                    AgentEvent tool;
                    tool.type = AgentEvent::Type::BlockStop;
                    tool.blockKind = "tool_use";
                    tool.toolId = "tu1";
                    tool.toolName = "Read";
                    tool.input = QJsonObject{{"file_path", "a.txt"}};
                    emit s->event(tool);
                    AgentEvent res;
                    res.type = AgentEvent::Type::ToolResult;
                    res.toolId = "tu1";
                    res.text = "hello";
                    emit s->event(res);
                    AgentEvent err;
                    err.type = AgentEvent::Type::Error;
                    err.errorType = "usage_limit";
                    err.text = "You've hit your 5-hour limit";
                    emit s->event(err);
                    emit s->finished(false, {}, {});
                });
                return s;
            }
        };
        QTemporaryDir dir;
        Database db(dir.filePath("f.db"), "sessions-failover");
        ProviderRegistry registry;
        auto owned = std::make_unique<CliProvider>();
        CliProvider *cli = owned.get();
        registry.add(std::move(owned));
        StatsController stats(db.connectionName());
        QDir().mkpath(dir.filePath("proj"));
        SessionManager sm(db.connectionName(), &registry, &stats);
        QStringList asked;
        sm.setLimitFailover([&asked](const QString &provider, const QString &) {
            asked << provider;
            return QString("second@example.com");
        });
        sm.ensureModel();
        sm.addProject(dir.filePath("proj"));
        QVERIFY(sm.send("read a.txt"));
        QVERIFY(waitIdle(sm));
        QCOMPARE(asked, QStringList({"cli-test"}));
        QCOMPARE(cli->requests.size(), 2);
        // The second request goes on from the partial turn (a note for the model only).
        const QJsonArray sent = cli->requests[1].messages;
        QCOMPARE(sent[sent.size() - 2].toObject()["role"].toString(), QString("assistant"));
        QCOMPARE(sent.last().toObject()["role"].toString(), QString("user"));
        QVERIFY(sent.last()
                    .toObject()["content"]
                    .toArray()
                    .last()
                    .toObject()["text"]
                    .toString()
                    .contains("Continue exactly where you left off"));
        QStringList kinds;
        QAbstractItemModel *t = sm.transcript();
        for (int r = 0; r < t->rowCount(); ++r)
            kinds << t->data(t->index(r, 0), TranscriptModel::KindRole).toString();
        QVERIFY2(!kinds.contains("error"), qPrintable(kinds.join(',')));
        QVERIFY(kinds.contains("notice"));
        QVERIFY(!sm.canRetry());
        // The note is not stored: the history is user, partial turn, answer.
        SessionStore store(db.connectionName());
        const QList<MessageRecord> stored = store.messages(sm.currentSessionId());
        QCOMPARE(stored.size(), 3);
        QCOMPARE(stored.last().role, QString("assistant"));
    }

    void statusSaysWhatTheModelIsDoing()
    {
        // Hidden thinking and a stalled call the CLI retries: the status line says so, and
        // "waiting for the model" is off while a tool runs (a quiet tool is not a stall).
        struct CliStream : ProviderStream {
            using ProviderStream::ProviderStream;
            void cancel() override {}
        };
        struct CliProvider : IProvider {
            QPointer<CliStream> s;
            QString id() const override { return "cli-status"; }
            QString displayName() const override { return "CLI"; }
            QList<ModelInfo> models() const override
            {
                ModelInfo m;
                m.id = "sub:status:a";
                m.provider = "cli-status";
                return {m};
            }
            bool isConfigured() const override { return true; }
            void setApiKey(const QString &) override {}
            void setModels(QList<ModelInfo>) override {}
            void setBaseUrl(const QString &) override {}
            bool runsOwnTools() const override { return true; }
            void testConnection(std::function<void(bool, QString)> done) override
            {
                done(true, {});
            }
            ProviderStream *stream(const ChatRequest &, QObject *parent) override
            {
                s = new CliStream(parent);
                return s;
            }
        };
        QTemporaryDir dir;
        Database db(dir.filePath("st.db"), "sessions-status");
        ProviderRegistry registry;
        auto owned = std::make_unique<CliProvider>();
        CliProvider *cli = owned.get();
        registry.add(std::move(owned));
        StatsController stats(db.connectionName());
        QDir().mkpath(dir.filePath("proj"));
        SessionManager sm(db.connectionName(), &registry, &stats);
        sm.ensureModel();
        sm.addProject(dir.filePath("proj"));
        QVERIFY(sm.send("think hard"));
        QTRY_VERIFY(cli->s);
        QVERIFY(sm.running());
        QVERIFY(sm.waitingForModel());
        QCOMPARE(sm.status(), QString("Waiting for the model"));
        QVERIFY(sm.quietMs() >= 0);

        using T = AgentEvent::Type;
        AgentEvent e;
        e.type = T::ThinkingProgress;
        e.usage.outputTokens = 1250;
        emit cli->s->event(e);
        QVERIFY(sm.status().startsWith("Thinking"));
        QVERIFY(sm.status().contains("tokens"));
        QVERIFY(sm.waitingForModel());

        AgentEvent r;
        r.type = T::Retrying;
        r.attempt = 2;
        r.maxAttempts = 10;
        r.waitedMs = 300000;
        emit cli->s->event(r);
        QVERIFY(sm.status().contains("5:00"));
        QVERIFY(sm.status().contains("2 of 10"));

        AgentEvent tool;
        tool.type = T::BlockStop;
        tool.blockKind = "tool_use";
        tool.toolId = "tu1";
        tool.toolName = "Bash";
        tool.input = QJsonObject{{"command", "make"}};
        emit cli->s->event(tool);
        QVERIFY(!sm.waitingForModel());

        AgentEvent req;
        req.type = T::Requesting;
        emit cli->s->event(req);
        QVERIFY(sm.waitingForModel());
        QCOMPARE(sm.status(), QString("Waiting for the model"));

        emit cli->s->finished(true, QJsonArray{QJsonObject{{"type", "text"}, {"text", "ok"}}},
                              "end_turn");
        QVERIFY(waitIdle(sm));
        QVERIFY(!sm.waitingForModel());
        QCOMPARE(sm.quietMs(), 0);
    }

    void cliGetsSkyrixToolsNotItsOwnSubagents()
    {
        // The Claude plan: Skyrix's subagents and browser over the MCP bridge, the CLI's own
        // Task tool off; Skyrix decides about each call, asking in the same approval card.
        struct OpenStream : ProviderStream {
            using ProviderStream::ProviderStream;
            void cancel() override {}
            void done()
            {
                emit finished(true, QJsonArray{QJsonObject{{"type", "text"}, {"text", "ok"}}},
                              "end_turn");
            }
        };
        struct HostProvider : IProvider {
            ChatRequest last;
            QPointer<OpenStream> current;
            QString id() const override { return "cli-host"; }
            bool acceptsHostTools() const override { return true; }
            QString displayName() const override { return "CLI"; }
            QList<ModelInfo> models() const override
            {
                ModelInfo m;
                m.id = "sub:host:a";
                m.provider = "cli-host";
                return {m};
            }
            bool isConfigured() const override { return true; }
            void setApiKey(const QString &) override {}
            void setModels(QList<ModelInfo>) override {}
            void setBaseUrl(const QString &) override {}
            bool runsOwnTools() const override { return true; }
            void testConnection(std::function<void(bool, QString)> done) override
            {
                done(true, {});
            }
            ProviderStream *stream(const ChatRequest &r, QObject *parent) override
            {
                last = r;
                current = new OpenStream(parent);
                return current;
            }
        };
        QTemporaryDir dir;
        Database db(dir.filePath("h.db"), "sessions-host");
        ProviderRegistry registry;
        auto owned = std::make_unique<HostProvider>();
        HostProvider *cli = owned.get();
        registry.add(std::move(owned));
        StatsController stats(db.connectionName());
        QDir().mkpath(dir.filePath("proj"));
        SessionManager sm(db.connectionName(), &registry, &stats);
        sm.ensureModel();
        sm.addProject(dir.filePath("proj"));
        sm.browser()->setAttached(true); // the browser panel is there
        LspHost lsp(dir.filePath("lsp.json"));
        sm.setLspHost(&lsp);
        QVERIFY(sm.send("go"));
        QTRY_VERIFY(cli->current);
        const ChatRequest &r = cli->last;
        QStringList names;
        for (const ToolSpec &t : r.hostTools)
            names << t.name;
        QVERIFY(names.contains("agent"));
        QVERIFY(names.contains("agent_control"));
        QVERIFY(names.contains("browser_click"));
        QVERIFY(names.contains("lsp"));
        QVERIFY(r.appendSystem.contains("mcp__skyrix__lsp"));
        QVERIFY(!names.contains("send_to_side_chat")); // no side chat open
        QVERIFY(r.disallowedTools.contains("Task"));
        QVERIFY(r.appendSystem.contains("mcp__skyrix__agent"));
        QVERIFY(r.runHostTool);

        // Allowed by the mode: runs at once.
        QString text;
        bool isError = true, answered = false;
        auto reply = [&](const QString &t, bool e, const QJsonArray &) {
            text = t;
            isError = e;
            answered = true;
        };
        r.runHostTool("agent_control", QJsonObject{{"action", "list"}}, QString(), reply);
        QTRY_VERIFY(answered);
        QVERIFY(!isError);
        // lsp only reads: no approval; the answer comes back over the bridge.
        answered = false;
        r.runHostTool("lsp", QJsonObject{{"operation", "symbols"}, {"path", "notes.txt"}},
                      QString(), reply);
        QTRY_VERIFY(answered);
        QVERIFY(isError);
        QVERIFY2(text.contains("notes.txt"), qPrintable(text));
        QVERIFY(sm.permissionRequest().isEmpty());

        // A click asks: the card shows it, the answer goes back over the bridge.
        answered = false;
        r.runHostTool("browser_click", QJsonObject{{"ref", "e3"}}, QString(), reply);
        QVERIFY(!answered);
        QTRY_VERIFY(!sm.permissionRequest().isEmpty());
        QCOMPARE(sm.permissionRequest()["tool"].toString(), QString("browser_click"));
        sm.deny();
        QVERIFY(answered);
        QVERIFY(isError);
        QVERIFY(sm.permissionRequest().isEmpty());
        cli->current->done();
        QVERIFY(waitIdle(sm));
    }

    void cliPromptsGoToTheApprovalCard()
    {
        // Claude Code (Ask mode, via the bridge) asks; the card shows it; the answer goes
        // back to the stream; "for this session" answers the same command next time.
        struct AskStream : ProviderStream {
            using ProviderStream::ProviderStream;
            QStringList answers;
            void cancel() override {}
            void answerPermission(const QString &id, bool allow, const QString &) override
            {
                answers << id + (allow ? "=allow" : "=deny");
            }
            void done()
            {
                emit finished(true, QJsonArray{QJsonObject{{"type", "text"}, {"text", "ok"}}},
                              "end_turn");
            }
            void ask(const QString &id, const QString &tool, const QJsonObject &input)
            {
                AgentEvent e;
                e.type = AgentEvent::Type::PermissionRequest;
                e.toolId = id;
                e.toolName = tool;
                e.input = input;
                emit event(e);
            }
        };
        struct AskProvider : IProvider {
            QPointer<AskStream> current;
            QString id() const override { return "cli-ask"; }
            QString displayName() const override { return "CLI"; }
            QList<ModelInfo> models() const override
            {
                ModelInfo m;
                m.id = "sub:ask:a";
                m.provider = "cli-ask";
                return {m};
            }
            bool isConfigured() const override { return true; }
            void setApiKey(const QString &) override {}
            void setModels(QList<ModelInfo>) override {}
            void setBaseUrl(const QString &) override {}
            bool runsOwnTools() const override { return true; }
            void testConnection(std::function<void(bool, QString)> done) override
            {
                done(true, {});
            }
            ProviderStream *stream(const ChatRequest &, QObject *parent) override
            {
                current = new AskStream(parent);
                AskStream *s = current;
                QTimer::singleShot(0, s,
                                   [s] { s->ask("1", "Bash", QJsonObject{{"command", "ls"}}); });
                return s;
            }
        };
        QTemporaryDir dir;
        Database db(dir.filePath("a.db"), "sessions-ask");
        ProviderRegistry registry;
        auto owned = std::make_unique<AskProvider>();
        AskProvider *cli = owned.get();
        registry.add(std::move(owned));
        StatsController stats(db.connectionName());
        QDir().mkpath(dir.filePath("proj"));
        SessionManager sm(db.connectionName(), &registry, &stats);
        sm.ensureModel();
        sm.addProject(dir.filePath("proj"));
        QSignalSpy changed(&sm, &SessionManager::permissionChanged);
        QVERIFY(sm.send("list files"));
        QTRY_VERIFY(!sm.permissionRequest().isEmpty());
        QVariantMap req = sm.permissionRequest();
        QCOMPARE(req["title"].toString(), QString("ls"));
        QCOMPARE(req["kind"].toString(), QString("execute"));
        QCOMPARE(req["preview"].toString(), QString("ls"));
        sm.approve("session");
        QCOMPARE(cli->current->answers, QStringList({"1=allow"}));
        QVERIFY(sm.permissionRequest().isEmpty());

        cli->current->ask("2", "Bash", QJsonObject{{"command", "ls"}}); // allowed for the session
        QCOMPARE(cli->current->answers, QStringList({"1=allow", "2=allow"}));
        cli->current->ask("3", "Write", QJsonObject{{"file_path", "a.txt"}, {"content", "x"}});
        QCOMPARE(sm.permissionRequest()["kind"].toString(), QString("edit"));
        sm.deny();
        QCOMPARE(cli->current->answers.last(), QString("3=deny"));
        // Writes allowed for the session: later ones pass but still get a checkpoint...
        QFile b(dir.filePath("proj/b.txt"));
        QVERIFY(b.open(QIODevice::WriteOnly));
        b.write("before");
        b.close();
        cli->current->ask("4", "Write", QJsonObject{{"file_path", "a.txt"}, {"content", "x"}});
        sm.approve("session");
        cli->current->ask("5", "Write", QJsonObject{{"file_path", "b.txt"}, {"content", "y"}});
        QCOMPARE(cli->current->answers.last(), QString("5=allow"));
        QVERIFY(sm.permissionRequest().isEmpty());
        QVERIFY(b.open(QIODevice::WriteOnly)); // what Claude Code's Write does
        b.write("after");
        b.close();
        // ...but outside the project the user is asked again.
        const QString elsewhere = QDir(dir.filePath("elsewhere")).absoluteFilePath("c.txt");
        cli->current->ask("6", "Write", QJsonObject{{"file_path", elsewhere}, {"content", "z"}});
        QVERIFY(!sm.permissionRequest().isEmpty());
        QVERIFY(sm.permissionRequest()["outside"].toBool());
        sm.deny();
        cli->current->done();
        QVERIFY(waitIdle(sm));
        bool checkpointed = false;
        const int turn =
            SessionStore(db.connectionName()).messages(sm.currentSessionId()).first().seq;
        const QVariantList changed2 = sm.turnChanges(turn);
        for (const QVariant &v : changed2)
            checkpointed = checkpointed || v.toMap()["path"].toString().endsWith("b.txt");
        QVERIFY2(checkpointed, "auto-allowed write has no checkpoint");
        QVERIFY(sm.permissionRequest().isEmpty());
        QVERIFY(changed.size() >= 3);
    }

    void claudePlanResumesThroughStorage()
    {
        // Two turns through the real Claude plan provider (fake CLI) and SQLite: the
        // stored history must hash exactly as the CLI session saw it, or resume would
        // silently become a fresh session with the conversation replayed.
        QTemporaryDir dir;
        QFile fx(dir.filePath("turn.jsonl"));
        QVERIFY(fx.open(QIODevice::WriteOnly));
        fx.write(fixture("claude_stream_turn.jsonl"));
        fx.close();
#ifdef Q_OS_WIN
        const QString cli = dir.filePath("fakeclaude.cmd");
        QFile f(cli);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("@echo off\r\n"
                "if \"%1\"==\"--help\" ( type \"%~dp0help.txt\" & exit /b 0 )\r\n"
                "echo %*> \"%~dp0args.txt\"\r\n"
                "setlocal EnableDelayedExpansion\r\n" // the first line: the input stays open
                "set /p line=\r\necho(!line!> \"%~dp0stdin.txt\"\r\n"
                "type \"%~dp0turn.jsonl\"\r\n");
#else
        const QString cli = dir.filePath("fakeclaude.sh");
        QFile f(cli);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\nd=$(dirname \"$0\")\n"
                "if [ \"$1\" = --help ]; then cat \"$d/help.txt\"; exit 0; fi\n"
                "echo \"$*\" > \"$d/args.txt\"\n"
                "head -n 1 > \"$d/stdin.txt\"\ncat \"$d/turn.jsonl\"\n");
        f.setPermissions(f.permissions() | QFileDevice::ExeUser);
#endif
        f.close();
        auto readArgs = [&] {
            QFile a(dir.filePath("args.txt"));
            a.open(QIODevice::ReadOnly);
            return QString::fromUtf8(a.readAll());
        };

        Database db(dir.filePath("p.db"), "sessions-plan");
        SessionStore settings(db.connectionName());
        ProviderRegistry registry;
        auto plan = std::make_unique<claudecli::Provider>();
        plan->setAccountSource([cli] {
            claudecli::AccountRef a;
            a.id = "acc";
            a.executable = cli;
            a.signedIn = true;
            a.env = QProcessEnvironment::systemEnvironment();
            a.models = R"([{"value":"opus","displayName":"Opus 5.5"}])"; // as the CLI reports them
            return a;
        });
        plan->setSessionMap([&](const QString &k) { return settings.setting("cli.session." + k); },
                            [&](const QString &k, const QString &v) {
                                settings.setSetting("cli.session." + k, v);
                            });
        registry.add(std::move(plan));
        StatsController stats(db.connectionName());
        QDir().mkpath(dir.filePath("proj"));
        SessionManager sm(db.connectionName(), &registry, &stats);
        sm.addProject(dir.filePath("proj"));
        sm.setModel("sub:claude:opus");
        QVERIFY(sm.send("first"));
        QVERIFY(waitIdle(sm));
        QVERIFY(readArgs().contains("--session-id"));
        QVERIFY(sm.send("second"));
        QVERIFY(waitIdle(sm));
        QVERIFY2(readArgs().contains("--resume cli-1"), qPrintable(readArgs()));
    }

    void historyRepairsDanglingToolUse()
    {
        QList<MessageRecord> msgs(3);
        msgs[0].role = "user";
        msgs[0].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "q"}}};
        msgs[1].role = "assistant";
        msgs[1].provider = "anthropic";
        msgs[1].content = QJsonArray{QJsonObject{
            {"type", "tool_use"}, {"id", "t1"}, {"name", "shell"}, {"input", QJsonObject()}}};
        msgs[2].role = "user";
        msgs[2].content = QJsonArray{QJsonObject{{"type", "text"}, {"text", "again"}}};
        const QJsonArray h = SessionManager::buildHistory(msgs, "anthropic");
        QCOMPARE(h.size(), 3);
        const QJsonArray c = h[2].toObject()["content"].toArray();
        QCOMPARE(c[0].toObject()["tool_use_id"].toString(), QStringLiteral("t1"));
        QVERIFY(c[0].toObject()["is_error"].toBool());
        QCOMPARE(c[1].toObject()["text"].toString(), QStringLiteral("again"));
        // Dangling at the very end: a result turn is appended.
        msgs.removeLast();
        QCOMPARE(SessionManager::buildHistory(msgs, "anthropic").size(), 3);
    }

    void errorThenRetry()
    {
        Env env;
        env.server.enqueue(
            {400,
             {},
             R"({"type":"error","error":{"type":"invalid_request_error","message":"bad"}})"});
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("hi"));
        QVERIFY(waitIdle(sm));
        auto *t = sm.transcript();
        QCOMPARE(t->data(t->index(1, 0), TranscriptModel::KindRole).toString(),
                 QStringLiteral("error"));
        QVERIFY(sm.canRetry());
        sm.retry();
        QVERIFY(sm.running());
        QVERIFY(!sm.canRetry());
        QVERIFY(waitIdle(sm));
        QVERIFY(!sm.canRetry()); // history now ends with the assistant turn
        SessionStore store(env.db.connectionName());
        QCOMPARE(store.messages(sm.currentSessionId()).size(), 2);
    }

    void stopCancels()
    {
        Env env;
        FakeHttpServer::Response r = sse("anthropic_text_turn.sse");
        r.body = r.body.left(r.body.indexOf("event: content_block_start")); // message_start only
        r.stall = true;
        env.server.enqueue(r);
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("long task"));
        QTest::qWait(200);
        QVERIFY(sm.running());
        sm.stop();
        QVERIFY(!sm.running());
        auto *t = sm.transcript();
        QCOMPARE(t->data(t->index(t->rowCount() - 1, 0), TranscriptModel::KindRole).toString(),
                 QStringLiteral("notice"));
        // The stopped turn is not stored; the next send merges both user turns.
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        QVERIFY(sm.send("next"));
        QVERIFY(waitIdle(sm));
        const QJsonObject body =
            QJsonDocument::fromJson(env.server.requests().last().body).object();
        QCOMPARE(body["messages"].toArray().size(), 1);
    }

    void queueDrainsInOrder()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("first"));
        QVERIFY(sm.running());
        QVERIFY(sm.send("second")); // queued, not sent yet
        QCOMPARE(sm.queue().size(), 1);
        QCOMPARE(sm.queue()[0].toMap()["text"].toString(), QStringLiteral("second"));
        QTRY_COMPARE_WITH_TIMEOUT(env.server.requests().size(), 2, 5000);
        QVERIFY(sm.queue().isEmpty());
        QVERIFY(waitIdle(sm));
        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sm.currentSessionId());
        QCOMPARE(msgs.size(), 4);
        QCOMPARE(msgs[2].content[0].toObject()["text"].toString(), QStringLiteral("second"));
    }

    void picturesGoWithTheMessageAndTheQueue()
    {
        Env env;
        QImage img(30, 20, QImage::Format_RGB32);
        img.fill(Qt::blue);
        const Attachment a = prepareImage(img, "shot.png", env.projectDir + "/../store");
        QVERIFY(a.error.isEmpty());
        const QVariantList pics{attachmentToVariant(a)};
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("", pics));          // a picture alone is a message
        QVERIFY(sm.send("and this?", pics)); // queued with its picture
        QCOMPARE(sm.queue()[0].toMap()["attachments"].toList().size(), 1);
        // The queue survives a restart with its pictures.
        {
            SessionManager again(env.db.connectionName(), &env.registry, &env.stats);
            again.openSession(sm.currentSessionId());
            QCOMPARE(again.queue()[0].toMap()["attachments"].toList().size(), 1);
        }
        QTRY_COMPARE_WITH_TIMEOUT(env.server.requests().size(), 2, 5000);
        QVERIFY(waitIdle(sm));
        const QJsonArray first =
            QJsonDocument::fromJson(env.server.requests()[0].body).object()["messages"].toArray();
        const QJsonArray content = first[0].toObject()["content"].toArray();
        QCOMPARE(content.size(), 1);
        QCOMPARE(content[0].toObject()["type"].toString(), QStringLiteral("image"));
        QVERIFY(!content[0].toObject().contains("skyrix_mention"));
        const QJsonArray second = lastRequest(env.server)["messages"].toArray();
        const QJsonArray last = second[2].toObject()["content"].toArray();
        QCOMPARE(last[0].toObject()["text"].toString(), QStringLiteral("and this?"));
        QCOMPARE(last[1].toObject()["type"].toString(), QStringLiteral("image"));

        // The transcript shows the picture-only message too, with its chip.
        auto *t = sm.transcript();
        int users = 0;
        for (int r = 0; r < t->rowCount(); ++r)
            if (t->data(t->index(r, 0), TranscriptModel::KindRole).toString() == "user") {
                ++users;
                QVERIFY(t->data(t->index(r, 0), TranscriptModel::MetaRole)
                            .toString()
                            .contains("\timage\t"));
            }
        QCOMPARE(users, 2);
    }

    // "Send now" while an official CLI works: the message goes into the turn, which runs on.
    void sendNowGoesIntoTheRunningTurn()
    {
        DrivenEnv env;
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.dir.filePath("proj"));
        QVERIFY(sm.send("build it"));
        QTRY_VERIFY(env.cli->s);
        AgentEvent tool;
        tool.type = AgentEvent::Type::BlockStop;
        tool.blockKind = "tool_use";
        tool.toolId = "tu1";
        tool.toolName = "Bash";
        tool.input = QJsonObject{{"command", "make"}};
        emit env.cli->s->event(tool);
        QVERIFY(sm.sendNow("and test it"));
        QVERIFY(sm.running());
        QVERIFY(!env.cli->s->cancelled);
        QCOMPARE(env.cli->requests.size(), 1);
        QCOMPARE(env.cli->s->steered.size(), 1);
        QCOMPARE(sm.queue().size(), 1); // shown as sent until the agent has read it
        QVERIFY(sm.queue()[0].toMap()["sending"].toBool());

        AgentEvent taken;
        taken.type = AgentEvent::Type::MessageTaken;
        taken.toolId = env.cli->s->steered[0];
        taken.input = QJsonObject{
            {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "building"}}}}};
        emit env.cli->s->event(taken);
        QVERIFY(sm.queue().isEmpty());
        env.cli->s->done("tested");
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.cli->requests.size(), 1); // one turn for both
        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sm.currentSessionId());
        QStringList roles;
        for (const MessageRecord &m : msgs)
            roles << m.role;
        QCOMPARE(roles, QStringList({"user", "assistant", "user", "assistant"}));
        QCOMPARE(msgs[2].content[0].toObject()["text"].toString(), QString("and test it"));

        // Stopped before the agent read it: the message is not lost, it waits in the queue.
        QVERIFY(sm.send("more"));
        QTRY_COMPARE(env.cli->requests.size(), 2);
        QTRY_VERIFY(env.cli->s);
        QVERIFY(sm.sendNow("wait"));
        sm.stop();
        QVERIFY(waitIdle(sm));
        QCOMPARE(sm.queue().size(), 1);
        QCOMPARE(sm.queue()[0].toMap()["text"].toString(), QString("wait"));
        QVERIFY(!sm.queue()[0].toMap().contains("sending"));
    }

    // A turn stopped by the plan's limit goes on by itself once the user switches accounts,
    // and Retry goes on from where the turn was instead of starting it again.
    void switchingAccountsGoesOn()
    {
        DrivenEnv env;
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        QStringList asked;
        sm.setLimitFailover([&asked](const QString &, const QString &account) {
            asked << account;
            return QString(); // no other account now
        });
        sm.ensureModel();
        sm.addProject(env.dir.filePath("proj"));
        QVERIFY(sm.send("build it"));
        QTRY_VERIFY(env.cli->s);
        // Switching while it works does not touch the turn.
        sm.accountSwitched("cli-driven", "Second");
        QVERIFY(sm.running());
        QVERIFY(!env.cli->s->cancelled);
        AgentEvent said;
        said.type = AgentEvent::Type::BlockStop;
        said.blockKind = "tool_use";
        said.toolId = "tu1";
        said.toolName = "Bash";
        said.input = QJsonObject{{"command", "make"}};
        emit env.cli->s->event(said);
        env.cli->s->limit();
        QVERIFY(waitIdle(sm));
        QCOMPARE(asked, QStringList({"acc-1"})); // the account the turn ran on
        sm.accountSwitched("another-plan", "X");
        QCOMPARE(env.cli->requests.size(), 1);
        sm.accountSwitched("cli-driven", "Second");
        QTRY_COMPARE(env.cli->requests.size(), 2);
        QVERIFY(env.cli->requests[1].note.contains("Continue exactly where you left off"));
        env.cli->s->done("built");
        QVERIFY(waitIdle(sm));
        sm.accountSwitched("cli-driven", "Third"); // nothing left to go on with
        QTest::qWait(50);
        QCOMPARE(env.cli->requests.size(), 2);
    }

    // Skyrix's own agent waits for a command: the message comes with the command's place in
    // the background, and how it ended is reported afterwards.
    void sendNowMovesACommandToTheBackground()
    {
        Env env;
#ifdef Q_OS_WIN
        const QString cmd = "Start-Sleep -Seconds 3; Write-Output finished";
#else
        const QString cmd = "sleep 3; echo finished";
#endif
        env.server.enqueue(toolTurn("toolu_a", "shell", {{"command", cmd}}));
        for (int i = 0; i < 3; ++i)
            env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("run it"));
        QTRY_VERIFY_WITH_TIMEOUT(!sm.permissionRequest().isEmpty(), 5000);
        sm.approve("once");
        QTest::qWait(300);
        QVERIFY(sm.sendNow("meanwhile?"));
        QTRY_COMPARE_WITH_TIMEOUT(env.server.requests().size(), 2, 2500); // not after 3 s
        const QByteArray body = env.server.requests()[1].body;
        QVERIFY(body.contains("meanwhile?"));
        QVERIFY(body.contains("runs on in the background"));
        // It ends by itself and the agent hears of it.
        QTRY_VERIFY_WITH_TIMEOUT(env.server.requests().size() >= 3, 15000);
        QVERIFY(env.server.requests()[2].body.contains("finished"));
        QVERIFY(waitIdle(sm));
        QVERIFY(sm.queue().isEmpty());
    }

    void sendNowInterruptsAndQueuePauses()
    {
        Env env;
        FakeHttpServer::Response stalled = sse("anthropic_text_turn.sse");
        stalled.body = stalled.body.left(stalled.body.indexOf("event: content_block_start"));
        stalled.stall = true;
        env.server.enqueue(stalled);
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("long"));
        QVERIFY(sm.send("later"));
        const QVariantList picture{
            QVariantMap{{"path", "C:/x/shot.png"}, {"name", "shot.png"}, {"kind", "image"}}};
        QVERIFY(sm.send("edit me", picture));
        QCOMPARE(sm.queue().size(), 2);
        QTest::qWait(150);

        // Edit: taken out of the queue, back to the composer.
        const QString editId = sm.queue()[1].toMap()["id"].toString();
        const QVariantMap edited = sm.takeQueued(editId);
        QCOMPARE(edited.value("text").toString(), QStringLiteral("edit me"));
        // The picture goes back to the composer with it.
        QCOMPARE(edited.value("attachments").toList().size(), 1);
        QCOMPARE(edited.value("attachments").toList()[0].toMap()["name"].toString(),
                 QStringLiteral("shot.png"));
        QCOMPARE(sm.queue().size(), 1);
        {
            // The queue survives a restart (it waits there until sent).
            SessionManager again(env.db.connectionName(), &env.registry, &env.stats);
            again.openSession(sm.currentSessionId());
            QCOMPARE(again.queue().size(), 1);
            QCOMPARE(again.queue()[0].toMap()["text"].toString(), QStringLiteral("later"));
        }

        // Ctrl+Enter: interrupts the running turn and sends immediately.
        QVERIFY(sm.sendNow("urgent"));
        QTRY_COMPARE_WITH_TIMEOUT(env.server.requests().size(), 2, 5000);
        const QJsonArray sent =
            QJsonDocument::fromJson(env.server.requests()[1].body).object()["messages"].toArray();
        QCOMPARE(sent.size(), 1); // "long" + "urgent" merged into one user turn
        QCOMPARE(sent[0].toObject()["content"].toArray().size(), 2);

        // The completed "urgent" turn drains the queue ("later").
        QTRY_COMPARE_WITH_TIMEOUT(env.server.requests().size(), 3, 5000);
        QVERIFY(waitIdle(sm));
        QVERIFY(sm.queue().isEmpty());
    }

    // Sending now while the agent writes keeps what it wrote: in the store, in the reopened
    // transcript between the two messages of the user, and in what the model gets next.
    void interruptedTurnStaysInHistory()
    {
        Env env;
        FakeHttpServer::Response stalled = sse("anthropic_text_turn.sse");
        stalled.body = stalled.body.left(
            stalled.body.indexOf("event: content_block_stop", stalled.body.indexOf("there.")));
        stalled.stall = true;
        env.server.enqueue(stalled);
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("long"));
        const QString sid = sm.currentSessionId();
        QTRY_VERIFY_WITH_TIMEOUT(sm.transcript()->rowCount() >= 3, 5000); // text streams
        QVERIFY(sm.sendNow("urgent"));
        QVERIFY(waitIdle(sm));

        // The model got its unfinished answer back between the two messages.
        const QJsonArray sent = sentMessages(env.server, 1);
        QCOMPARE(sent.size(), 3);
        QCOMPARE(sent[1].toObject()["role"].toString(), QStringLiteral("assistant"));
        const QJsonArray partial = sent[1].toObject()["content"].toArray();
        QCOMPARE(partial.size(), 1); // the text; unsigned thinking is never resent
        QCOMPARE(partial[0].toObject()["text"].toString(), QStringLiteral("Hello there."));

        SessionStore store(env.db.connectionName());
        const QList<MessageRecord> msgs = store.messages(sid);
        QCOMPARE(msgs.size(), 4); // long, its unfinished answer, urgent, the answer
        QCOMPARE(msgs[1].role, QStringLiteral("assistant"));
        QCOMPARE(msgs[1].stopReason, QStringLiteral("interrupted"));

        SessionManager again(env.db.connectionName(), &env.registry, &env.stats);
        again.openSession(sid);
        auto *t = again.transcript();
        QStringList kinds;
        for (int r = 0; r < t->rowCount(); ++r)
            kinds << t->data(t->index(r, 0), TranscriptModel::KindRole).toString();
        QCOMPARE(kinds,
                 QStringList({"user", "assistant", "notice", "user", "thinking", "assistant"}));
        QCOMPARE(t->data(t->index(1, 0), TranscriptModel::TextRole).toString(),
                 QStringLiteral("Hello there."));
    }

    // Skyrix crashed (or was closed) while the agent worked: what the turn had said and done
    // is back at the next start, and the conversation goes on from it.
    void turnCutOffByACrashComesBack()
    {
        Env env;
        FakeHttpServer::Response stalled = sse("anthropic_text_turn.sse");
        stalled.body = stalled.body.left(stalled.body.indexOf("event: message_delta"));
        stalled.stall = true;
        env.server.enqueue(stalled);
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionStore store(env.db.connectionName());
        QString sid;
        {
            SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
            sm.ensureModel();
            sm.addProject(env.projectDir);
            QVERIFY(sm.send("long"));
            sid = sm.currentSessionId();
            QTRY_VERIFY_WITH_TIMEOUT(sm.transcript()->rowCount() >= 3, 5000);
            QTest::qWait(200); // the block ends
        } // gone without the turn ending
        QCOMPARE(store.messages(sid).size(), 1);
        QCOMPARE(store.recoverTurns(), 1);
        QCOMPARE(store.recoverTurns(), 0); // once
        const QList<MessageRecord> msgs = store.messages(sid);
        QCOMPARE(msgs.size(), 2);
        QCOMPARE(msgs[1].role, QStringLiteral("assistant"));
        QCOMPARE(msgs[1].stopReason, QStringLiteral("closed"));

        SessionManager again(env.db.connectionName(), &env.registry, &env.stats);
        again.openSession(sid);
        auto *t = again.transcript();
        QCOMPARE(t->rowCount(), 3); // the message, the answer, a notice
        QCOMPARE(t->data(t->index(1, 0), TranscriptModel::TextRole).toString(),
                 QStringLiteral("Hello there."));
        QVERIFY(again.canRetry());
        QVERIFY(again.send("go on"));
        QVERIFY(waitIdle(again));
        QCOMPARE(sentMessages(env.server, 1).size(), 3); // the model knows what it said
        QCOMPARE(store.recoverTurns(), 0);               // a finished turn leaves nothing
    }

    // A failed turn keeps its text too, and Retry still answers the message again.
    void failedTurnKeepsTextAndRetries()
    {
        Env env;
        FakeHttpServer::Response cut = sse("anthropic_text_turn.sse");
        cut.body = cut.body.left(cut.body.indexOf("event: content_block_stop",
                                                  cut.body.indexOf("there."))); // then closes
        env.server.enqueue(cut);
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("hi"));
        QVERIFY(waitIdle(sm));
        const QString sid = sm.currentSessionId();
        SessionStore store(env.db.connectionName());
        QCOMPARE(store.messages(sid).size(), 2);
        QCOMPARE(store.messages(sid).last().stopReason, QStringLiteral("failed"));
        QVERIFY(sm.canRetry());
        sm.retry();
        QVERIFY(waitIdle(sm));
        // The retry asks with the message alone: the unfinished answer is not prefilled.
        QCOMPARE(sentMessages(env.server, 1).size(), 1);
        QCOMPARE(store.messages(sid).size(), 3);
        QCOMPARE(store.messages(sid).last().stopReason, QStringLiteral("end_turn"));
    }

    void stopPausesQueue()
    {
        Env env;
        FakeHttpServer::Response stalled = sse("anthropic_text_turn.sse");
        stalled.body = stalled.body.left(stalled.body.indexOf("event: content_block_start"));
        stalled.stall = true;
        env.server.enqueue(stalled);
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.projectDir);
        QVERIFY(sm.send("long"));
        QVERIFY(sm.send("queued"));
        QTest::qWait(150);
        sm.stop();
        QTest::qWait(100);
        QCOMPARE(sm.queue().size(), 1); // paused, not sent
        QCOMPARE(env.server.requests().size(), 1);
        sm.sendQueuedNow(sm.queue()[0].toMap()["id"].toString());
        QVERIFY(sm.queue().isEmpty());
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.server.requests().size(), 2);
        sm.removeQueued("missing"); // no-op
    }

    void noProviderShowsError()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("n.db"), "noprov-test");
        ProviderRegistry empty;
        SessionManager sm(db.connectionName(), &empty, nullptr);
        sm.addProject(dir.path());
        QVERIFY(sm.send("hi"));
        QVERIFY(!sm.running());
        auto *t = sm.transcript();
        QCOMPARE(t->rowCount(), 2);
        QCOMPARE(t->data(t->index(1, 0), TranscriptModel::KindRole).toString(),
                 QStringLiteral("error"));
    }

    // Sandbox: the first message waits for the worktree, then the agent works there; the
    // changes apply to the project folder, or the sandbox is discarded.
    void sandboxSessionWorksInItsWorktree()
    {
        Env env;
        env.server.enqueue(sse("anthropic_text_turn.sse"));
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        QDir().mkpath(env.projectDir + "/.git"); // a repository (enough for the toggle)
        sm.addProject(env.projectDir);
        QVERIFY(sm.sandboxAvailable());
        auto fake = std::make_unique<FakeSandbox>();
        FakeSandbox *sb = fake.get();
        sb->dir = env.dir.filePath("wt/proj-fix");
        sm.setSandboxService(std::move(fake));
        sm.setSandbox(true);

        QVERIFY(sm.send("fix the bug"));
        QVERIFY(sm.sandboxInfo()["preparing"].toBool());
        QCOMPARE(env.server.requests().size(), 0); // not before the worktree exists
        QTRY_VERIFY(sm.sandboxInfo()["active"].toBool());
        QVERIFY(waitIdle(sm));
        QCOMPARE(env.server.requests().size(), 1);
        const QJsonObject body = lastRequest(env.server);
        const QString system =
            QJsonDocument(body["system"].toArray()).toJson() + body["system"].toString();
        QVERIFY2(system.contains(QDir::toNativeSeparators(sb->dir).replace("\\", "\\\\")) ||
                     system.contains(QDir::toNativeSeparators(sb->dir)),
                 qPrintable(system.left(400)));
        QCOMPARE(QDir::cleanPath(sm.currentRoot()), QDir::cleanPath(sb->dir));
        QCOMPARE(sm.sandboxInfo()["branch"].toString(), QString("skyrix/fix-1"));
        QVERIFY(
            sm.projects().first().toMap()["sessions"].toList().first().toMap()["sandbox"].toBool());

        sm.applySandbox();
        QCOMPARE(sb->applied, 1);
        QCOMPARE(sm.sandboxInfo()["changes"].toInt(), 0);

        sm.discardSandbox();
        QCOMPARE(sb->discarded, 1);
        QVERIFY(!sm.sandboxInfo()["active"].toBool());
        QCOMPARE(QDir::cleanPath(sm.currentRoot()), QDir::cleanPath(env.projectDir));
    }

    // A stopped turn of a CLI that tells its calls: each is recorded, the turn itself is not.
    void callsOfACliAreRecordedOnce()
    {
        DrivenEnv env;
        SessionManager sm(env.db.connectionName(), &env.registry, &env.stats);
        sm.ensureModel();
        sm.addProject(env.dir.filePath("proj"));
        QVERIFY(sm.send("go"));
        QTRY_VERIFY(env.cli->s);
        AgentEvent e;
        e.type = AgentEvent::Type::CallUsage;
        e.messageId = "m1";
        e.model = "claude-opus-5-6";
        e.conversation = "cli-1";
        e.usage = {10, 1, 100, 0};
        emit env.cli->s->event(e);
        e.usage.outputTokens = 90;
        emit env.cli->s->event(e);
        e.messageId = "m2";
        emit env.cli->s->event(e);
        sm.stop();
        const auto t =
            UsageStore(env.db.connectionName()).totals(QDateTime::fromMSecsSinceEpoch(0));
        QCOMPARE(t.requests, 2);
        QCOMPARE(t.totalTokens(), 400);
    }
};

QTEST_MAIN(TestSessions)
#include "test_sessions.moc"
