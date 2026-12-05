#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

#include "FakeHttpServer.h"
#include "core/SkillInstaller.h"
#include "core/Skills.h"

using namespace skyrix;

class TestSkillInstaller : public QObject {
    Q_OBJECT

    static FakeHttpServer::Response json(const QJsonObject &o)
    {
        return {200, {{"Content-Type", "application/json"}}, QJsonDocument(o).toJson()};
    }
    static FakeHttpServer::Response text(const QByteArray &body) { return {200, {}, body}; }
    static QJsonObject blob(const QString &path, qint64 size = 10, const QString &mode = "100644")
    {
        return {{"path", path}, {"type", "blob"}, {"mode", mode}, {"size", size}};
    }
    static SkillPackage run(SkillInstaller &inst, const QString &link)
    {
        SkillPackage out;
        bool done = false;
        inst.preview(link, [&](const SkillPackage &p) {
            out = p;
            done = true;
        });
        QTest::qWaitFor([&] { return done; }, 10000);
        return out;
    }

private slots:
    void choicesAreOnePerSkillRepoNamedFirst()
    {
        // Layout of nextlevelbuilder/ui-ux-pro-max-skill: the skills in .claude/skills and the
        // same ones packaged again in cli/assets/skills.
        const QStringList dirs = {".claude/skills/brand", ".claude/skills/design",
                                  ".claude/skills/ui-ux-pro-max", "cli/assets/skills/brand",
                                  "cli/assets/skills/design"};
        const auto c = SkillInstaller::choicesFor(dirs, "ui-ux-pro-max-skill");
        QCOMPARE(c.size(), 3);
        QCOMPARE(c[0].first, QStringLiteral("ui-ux-pro-max")); // named like the repository
        QCOMPARE(c[0].second, QStringLiteral(".claude/skills/ui-ux-pro-max"));
        QCOMPARE(c[1].first, QStringLiteral("brand"));
        QCOMPARE(c[1].second, QStringLiteral(".claude/skills/brand")); // not the packaged copy
        QCOMPARE(c[2].first, QStringLiteral("design"));
        // skills/ wins over a copy elsewhere; a root SKILL.md is named after the repository.
        const auto d = SkillInstaller::choicesFor({"examples/pdf", "skills/pdf", ""}, "docs");
        QCOMPARE(d.size(), 2);
        QCOMPARE(d[0].first, QStringLiteral("docs"));
        QCOMPARE(d[1].second, QStringLiteral("skills/pdf"));
    }

    void parsesLinks()
    {
        auto s = SkillSource::parse("https://skills.sh/vercel-labs/skills/find-skills");
        QCOMPARE(s.owner, QString("vercel-labs"));
        QCOMPARE(s.repo, QString("skills"));
        QCOMPARE(s.skill, QString("find-skills"));
        QVERIFY(s.ref.isEmpty() && s.error.isEmpty());

        s = SkillSource::parse("https://github.com/o/r/tree/main/skills/pdf");
        QCOMPARE(s.ref, QString("main"));
        QCOMPARE(s.path, QString("skills/pdf"));
        s = SkillSource::parse("https://github.com/o/r/blob/dev/skills/pdf/SKILL.md");
        QCOMPARE(s.ref, QString("dev"));
        QCOMPARE(s.path, QString("skills/pdf"));
        s = SkillSource::parse("https://raw.githubusercontent.com/o/r/main/x/SKILL.md");
        QCOMPARE(s.path, QString("x"));
        s = SkillSource::parse("npx skills add https://github.com/o/r --skill grill-me");
        QCOMPARE(s.repo, QString("r"));
        QCOMPARE(s.skill, QString("grill-me"));
        s = SkillSource::parse("o/r");
        QCOMPARE(s.owner, QString("o"));
        QVERIFY(!SkillSource::parse("https://skills.sh/site/example.com/x").error.isEmpty());
        QVERIFY(!SkillSource::parse("https://example.com/x").error.isEmpty());
        QVERIFY(!SkillSource::parse("").error.isEmpty());
        QCOMPARE(SkillInstaller::folderName("My_Skill  Name!"), QString("my-skill-name"));
    }

    void previewsAndInstallsFromSkillsSh()
    {
        FakeHttpServer server;
        QNetworkAccessManager nam;
        QTemporaryDir dir;
        SkillInstaller inst(&nam, dir.filePath("skills"), QUrl(server.baseUrl()),
                            QUrl(server.baseUrl()));
        server.enqueue(json({{"default_branch", "main"}}));
        server.enqueue(json(
            {{"tree", QJsonArray{blob("README.md"), blob("skills/other/SKILL.md"),
                                 blob("skills/pdf/SKILL.md"), blob("skills/pdf/references/a.md"),
                                 blob("skills/pdf/link", 5, "120000"), blob("skills/pdf/../evil"),
                                 QJsonObject{{"path", "skills/pdf/sub"}, {"type", "commit"}}}}}));
        // Files of the folder, sorted.
        server.enqueue(text("---\nname: pdf\ndescription: PDFs.\n---\nUse it.\n"));
        // The preview reads SKILL.md only; fetch() brings the rest.
        SkillPackage p = run(inst, "https://skills.sh/o/r/pdf");
        QVERIFY2(p.ok(), qPrintable(p.error));
        QCOMPARE(p.name, QString("pdf"));
        QCOMPARE(p.description, QString("PDFs."));
        QCOMPARE(p.source.path, QString("skills/pdf"));
        QCOMPARE(p.listing.size(), 2); // no symlink, no traversal, no submodule
        QCOMPARE(p.files.size(), 1);
        QVERIFY(!p.complete());
        QCOMPARE(p.size, 20);
        QCOMPARE(server.requests().size(), 3);
        QCOMPARE(server.requests()[0].path, QByteArray("/repos/o/r"));
        QCOMPARE(server.requests()[1].path, QByteArray("/repos/o/r/git/trees/main?recursive=1"));
        QCOMPARE(server.requests()[2].path, QByteArray("/o/r/main/skills/pdf/SKILL.md"));
        QCOMPARE(server.requests()[0].headers.value("user-agent"), QByteArray("SkyrixCode"));

        server.enqueue(text("Reference."));
        QList<int> progress;
        bool fetched = false;
        inst.fetch(
            p, [&](int done, int total) { progress << done << total; },
            [&](const SkillPackage &full) {
                p = full;
                fetched = true;
            });
        QVERIFY(QTest::qWaitFor([&] { return fetched; }, 10000));
        QVERIFY2(p.error.isEmpty(), qPrintable(p.error));
        QVERIFY(p.complete());
        QCOMPARE(progress, QList<int>({2, 2}));
        QCOMPARE(server.requests()[3].path, QByteArray("/o/r/main/skills/pdf/references/a.md"));

        // Written on a worker thread; the result comes back on this one, never inline.
        QString installed, err;
        bool written = false;
        inst.install(p, [&](const QString &d, const QString &e) {
            QCOMPARE(QThread::currentThread(), qApp->thread());
            installed = d;
            err = e;
            written = true;
        });
        QVERIFY(!written);
        QVERIFY(QTest::qWaitFor([&] { return written; }, 10000));
        QVERIFY2(!installed.isEmpty(), qPrintable(err));
        QVERIFY(QFile::exists(installed + "/SKILL.md"));
        QVERIFY(QFile::exists(installed + "/references/a.md"));
        QVERIFY(QFile::exists(installed + "/.skyrix-source.json"));
        // The catalog sees it.
        SkillCatalog cat(dir.filePath("skills"), {});
        QVERIFY(cat.find("pdf", {}));
        // Installing again replaces it (update).
        QVERIFY(!SkillInstaller::writePackage(dir.filePath("skills"), p, &err).isEmpty());
        QCOMPARE(QDir(dir.filePath("skills")).entryList(QDir::Dirs | QDir::NoDotAndDotDot),
                 QStringList({"pdf"}));
    }

    void matchesByFrontmatterNameAndOffersChoices()
    {
        FakeHttpServer server;
        QNetworkAccessManager nam;
        QTemporaryDir dir;
        SkillInstaller inst(&nam, dir.filePath("skills"), QUrl(server.baseUrl()),
                            QUrl(server.baseUrl()));
        // Folder name differs from the skill's name: found through SKILL.md.
        server.enqueue(
            json({{"tree", QJsonArray{blob("skills/a/SKILL.md"), blob("skills/b/SKILL.md")}}}));
        server.enqueue(text("---\nname: alpha\ndescription: A.\n---\n"));
        server.enqueue(text("---\nname: grill-me\ndescription: G.\n---\n"));
        server.enqueue(text("---\nname: grill-me\ndescription: G.\n---\n")); // the preview
        SkillPackage p = run(inst, "https://github.com/o/r/tree/main --skill Grill_Me");
        QVERIFY2(p.ok(), qPrintable(p.error));
        QCOMPARE(p.source.path, QString("skills/b"));

        // No name and several skills: the choices come back.
        server.enqueue(
            json({{"tree", QJsonArray{blob("skills/a/SKILL.md"), blob("skills/b/SKILL.md")}}}));
        p = run(inst, "https://github.com/o/r/tree/main");
        QVERIFY(!p.ok());
        QCOMPARE(p.choices.size(), 2);
        QCOMPARE(p.choices[0].second, QString("skills/a"));
    }

    void reportsLimitsAndMissingSkills()
    {
        FakeHttpServer server;
        QNetworkAccessManager nam;
        QTemporaryDir dir;
        SkillInstaller inst(&nam, dir.filePath("skills"), QUrl(server.baseUrl()),
                            QUrl(server.baseUrl()));
        server.enqueue({403, {{"x-ratelimit-remaining", "0"}}, "{}"});
        QVERIFY(run(inst, "https://skills.sh/o/r/x").error.contains("limit"));
        server.enqueue(json({{"tree", QJsonArray{blob("README.md")}}}));
        QVERIFY(run(inst, "https://github.com/o/r/tree/main").error.contains("SKILL.md"));
        server.enqueue(
            json({{"tree", QJsonArray{blob("SKILL.md", SkillInstaller::kMaxBytes + 1)}}}));
        QVERIFY(run(inst, "https://github.com/o/r/tree/main").error.contains("MB"));
        // Many files are fine (real skills ship asset libraries), beyond the limit they are not.
        QJsonArray many{blob("SKILL.md")};
        for (int i = 0; i < 1700; ++i)
            many.append(blob(QStringLiteral("assets/c%1.css").arg(i), 1));
        server.enqueue(json({{"tree", many}}));
        server.enqueue(text("---\nname: big\ndescription: B.\n---\n"));
        const SkillPackage big = run(inst, "https://github.com/o/r/tree/main");
        QVERIFY2(big.ok(), qPrintable(big.error));
        QCOMPARE(big.listing.size(), 1701);
    }
};

QTEST_GUILESS_MAIN(TestSkillInstaller)
#include "test_skill_installer.moc"
