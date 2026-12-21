#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "FakeHttpServer.h"
#include "app/ModelReleaseFeed.h"
#include "core/ModelReleases.h"
#include "providers/claude_cli/ClaudeCliProvider.h"

using namespace skyrix;

namespace {

// models.dev's api.json in miniature: two providers, Anthropic with a dated snapshot and an
// alias next to the plain ids.
QByteArray catalog(bool withNew)
{
    auto model = [](const char *id, const char *name, const char *date) {
        return QJsonObject{{"id", id},
                           {"name", name},
                           {"release_date", date},
                           {"limit", QJsonObject{{"context", 1000000}, {"output", 128000}}}};
    };
    QJsonObject models{
        {"claude-opus-5-5", model("claude-opus-5-5", "Claude Opus 5.5", "2026-09-22")},
        {"claude-sonnet-5-5", model("claude-sonnet-5-5", "Claude Sonnet 5.5", "2026-09-28")},
        {"claude-sonnet-5", model("claude-sonnet-5", "Claude Sonnet 5", "2026-06-29")},
        {"claude-haiku-5-5", model("claude-haiku-5-5", "Claude Haiku 5.5", "2026-10-07")},
        {"claude-opus-4-5-20251101",
         model("claude-opus-4-5-20251101", "Claude Opus 4.5", "2025-11-24")},
        {"claude-opus-4-5", model("claude-opus-4-5", "Claude Opus 4.5 (latest)", "2025-11-24")},
        {"claude-3-7-sonnet-latest", model("claude-3-7-sonnet-latest", "x", "2025-02-19")},
    };
    if (withNew) {
        models.insert("claude-opus-5-6", model("claude-opus-5-6", "Claude Opus 5.6", "2026-12-21"));
        models.insert("claude-sonnet-5-6",
                      model("claude-sonnet-5-6", "Claude Sonnet 5.6", "2026-12-21"));
    }
    return QJsonDocument(QJsonObject{{"openai", QJsonObject{{"models", QJsonObject{}}}},
                                     {"anthropic", QJsonObject{{"models", models}}}})
        .toJson();
}

// What Claude Code 2.1.346 answers to `initialize` (shortened).
QJsonArray cliModels()
{
    const QJsonArray levels{"low", "medium", "high", "xhigh", "max"};
    auto m = [&](const char *value, const char *resolved, const char *name) {
        QJsonObject o{{"value", value},
                      {"displayName", name},
                      {"description", "For complex work"},
                      {"supportsEffort", true},
                      {"supportedEffortLevels", levels},
                      {"supportsAdaptiveThinking", true}};
        if (*resolved)
            o.insert("resolvedModel", resolved);
        return o;
    };
    return {m("default", "claude-opus-5-5", "Default (recommended)"),
            m("opus", "claude-opus-5-5", "Opus 5.5"),
            m("sonnet", "claude-sonnet-5-5", "Sonnet 5.5"),
            m("haiku", "claude-haiku-5-5", "Haiku 5.5"), m("claude-opus-4-8", "", "Opus 4.8")};
}

} // namespace

class TestModelReleases : public QObject {
    Q_OBJECT
private slots:
    void parsesPlainClaudeIds()
    {
        QString family;
        int version = 0;
        QVERIFY(modelreleases::parseId("claude-opus-5-6", &family, &version));
        QCOMPARE(family, QStringLiteral("opus"));
        QCOMPARE(version, 5006);
        QVERIFY(modelreleases::parseId("claude-sonnet-5", &family, &version));
        QCOMPARE(version, 5000);
        QVERIFY(!modelreleases::parseId("claude-opus-4-5-20251101", &family, &version));
        QVERIFY(!modelreleases::parseId("claude-3-7-sonnet-latest", &family, &version));
        QVERIFY(!modelreleases::parseId("opus", &family, &version));
    }

    void readsTheCatalog()
    {
        const auto models = modelreleases::parseClaude(catalog(true));
        QCOMPARE(models.size(), 7); // 5 + 2 new; the snapshot and the "latest" alias are out
        QCOMPARE(models.first().version, 5006);
        QStringList names;
        for (const auto &m : models)
            names << m.name;
        QVERIFY(names.contains("Opus 5.6"));
        QVERIFY(names.contains("Sonnet 5"));
        QVERIFY(names.contains("Opus 4.5"));
        QCOMPARE(models.first().released, QDate(2026, 12, 21));
        QCOMPARE(models.first().contextWindow, 1000000);
        QVERIFY(modelreleases::parseClaude("not json").isEmpty());
    }

    void addsOnlyWhatTheCliDoesNotKnow()
    {
        const auto released = modelreleases::parseClaude(catalog(true));
        const QJsonArray added = modelreleases::newerThanCli(cliModels(), released);
        // Opus 5.6 and Sonnet 5.6; not the older Opus 4.5 or Sonnet 5 the CLI leaves out, and
        // no Fable (the CLI lists no Fable here).
        QCOMPARE(added.size(), 2);
        QStringList ids;
        for (const auto &v : added)
            ids << v.toObject().value("value").toString();
        QVERIFY(ids.contains("claude-opus-5-6"));
        QVERIFY(ids.contains("claude-sonnet-5-6"));
        const QJsonObject opus = added.at(ids.indexOf("claude-opus-5-6")).toObject();
        QCOMPARE(opus.value("displayName").toString(), QStringLiteral("Opus 5.6"));
        QCOMPARE(opus.value("resolvedModel").toString(), QStringLiteral("claude-opus-5-6"));
        QCOMPARE(opus.value("supportedEffortLevels").toArray().size(), 5);
        QVERIFY(opus.value("supportsAdaptiveThinking").toBool());
        QVERIFY(!opus.contains("description")); // the 5.5 description is not its own

        // A CLI that knows them already (its alias now means 5.6): nothing to add.
        QJsonArray newer = cliModels();
        QJsonObject o = newer[1].toObject();
        o["resolvedModel"] = "claude-opus-5-6";
        o["displayName"] = "Opus 5.6";
        newer[1] = o;
        QJsonObject s = newer[2].toObject();
        s["resolvedModel"] = "claude-sonnet-5-6";
        s["displayName"] = "Sonnet 5.6";
        newer[2] = s;
        QVERIFY(modelreleases::newerThanCli(newer, released).isEmpty());
        QVERIFY(modelreleases::newerThanCli(cliModels(), {}).isEmpty());

        // One model under two ids: listed once.
        ReleasedModel six{"claude-opus-6", "Opus 6", "opus", 6000, {}, 0, 0};
        ReleasedModel sixZero = six;
        sixZero.id = "claude-opus-6-0";
        QCOMPARE(modelreleases::newerThanCli(cliModels(), {six, sixZero}).size(), 1);
    }

    void planListsTheNewModelsFirst()
    {
        claudecli::Provider p;
        const QString models =
            QString::fromUtf8(QJsonDocument(cliModels()).toJson(QJsonDocument::Compact));
        p.setAccountSource([models] {
            claudecli::AccountRef ref;
            ref.id = "a";
            ref.executable = "claude";
            ref.signedIn = true;
            ref.plan = "max";
            ref.models = models;
            return ref;
        });
        QList<ReleasedModel> released;
        p.setReleaseSource([&released] { return released; });
        QCOMPARE(p.models().size(), 4); // without the catalog: as the CLI says ("default" out)

        released = modelreleases::parseClaude(catalog(true));
        const QList<ModelInfo> list = p.models();
        QCOMPARE(list.size(), 6);
        QCOMPARE(list[0].id, QStringLiteral("sub:claude:claude-opus-5-6"));
        QCOMPARE(list[0].displayName, QStringLiteral("Opus 5.6"));
        QVERIFY(list[0].supportsEffort);
        QCOMPARE(list[1].id, QStringLiteral("sub:claude:opus")); // Opus 5.5 next
        QCOMPARE(list[3].id, QStringLiteral("sub:claude:claude-sonnet-5-6"));
        QCOMPARE(list[3].provider, p.id());
    }

    void feedFetchesCachesAndRevalidates()
    {
        QTemporaryDir dir;
        const QString cache = dir.filePath("model-releases.json");
        FakeHttpServer server;
        server.enqueue({200, {{"ETag", "\"v1\""}}, catalog(false)});
        QNetworkAccessManager nam;
        {
            ModelReleaseFeed feed(&nam, cache);
            feed.setUrl(QUrl(server.baseUrl() + "/api.json"));
            QSignalSpy changed(&feed, &ModelReleaseFeed::changed);
            feed.fetch();
            QTRY_COMPARE(changed.size(), 1);
            QCOMPARE(feed.claudeModels().size(), 5);
            QVERIFY(feed.fetchedAt().isValid());
            // Fresh: no new request within six hours.
            feed.fetchIfDue();
            QVERIFY(!feed.fetching());
        }
        // Next start: the cached copy without the network, then a 304 keeps it.
        ModelReleaseFeed feed(&nam, cache);
        feed.setUrl(QUrl(server.baseUrl() + "/api.json"));
        feed.loadCache();
        QCOMPARE(feed.claudeModels().size(), 5);
        QCOMPARE(feed.claudeModels().first().name, QStringLiteral("Haiku 5.5")); // 5.5s by family
        server.enqueue({304, {}, {}});
        feed.fetch();
        QTRY_VERIFY(!feed.fetching());
        QCOMPARE(server.requests().last().headers.value("if-none-match"), QByteArray("\"v1\""));
        QCOMPARE(feed.claudeModels().size(), 5);

        // The catalog changes: the new models arrive and are cached.
        QSignalSpy changed(&feed, &ModelReleaseFeed::changed);
        server.enqueue({200, {{"ETag", "\"v2\""}}, catalog(true)});
        feed.fetch();
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(feed.claudeModels().first().id, QStringLiteral("claude-opus-5-6"));
        // A broken answer keeps the list.
        server.enqueue({500, {}, "oops"});
        feed.fetch();
        QTRY_VERIFY(!feed.fetching());
        QCOMPARE(feed.claudeModels().size(), 7);

        ModelReleaseFeed again(&nam, cache);
        again.loadCache();
        QCOMPARE(again.claudeModels().size(), 7);
        QCOMPARE(again.claudeModels().first().contextWindow, 1000000);
    }
};

QTEST_MAIN(TestModelReleases)
#include "test_modelreleases.moc"
