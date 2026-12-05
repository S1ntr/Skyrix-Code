#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

#include "FakeHttpServer.h"
#include "core/Archive.h"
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

    static quint32 crc32(const QByteArray &d)
    {
        quint32 c = 0xffffffffu;
        for (const char ch : d) {
            c ^= quint8(ch);
            for (int k = 0; k < 8; ++k)
                c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
        }
        return ~c;
    }
    static void le32(QByteArray &b, quint32 v)
    {
        for (int i = 0; i < 4; ++i)
            b.append(char((v >> (8 * i)) & 0xff));
    }
    static void le16(QByteArray &b, quint16 v)
    {
        b.append(char(v & 0xff));
        b.append(char(v >> 8));
    }
    // gzip with stored (uncompressed) deflate blocks: valid input for any inflater.
    static QByteArray gzip(const QByteArray &data)
    {
        QByteArray g("\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\xff", 10);
        qsizetype off = 0;
        do {
            const quint16 n = quint16(qMin<qsizetype>(65535, data.size() - off));
            const bool last = off + n >= data.size();
            g.append(char(last ? 1 : 0));
            le16(g, n);
            le16(g, quint16(~n));
            g.append(data.mid(off, n));
            off += n;
        } while (off < data.size());
        le32(g, crc32(data));
        le32(g, quint32(data.size()));
        return g;
    }
    static QByteArray tarEntry(const QByteArray &name, const QByteArray &body, char type = '0')
    {
        QByteArray h(512, '\0');
        h.replace(0, name.size(), name);
        const QByteArray mode = "0000644";
        h.replace(100, mode.size(), mode);
        const QByteArray size = QByteArray::number(body.size(), 8).rightJustified(11, '0');
        h.replace(124, size.size(), size);
        h[156] = type;
        QByteArray out = h + body;
        out.append(QByteArray((512 - body.size() % 512) % 512, '\0'));
        return out;
    }
    static QByteArray zipStored(const QList<QPair<QByteArray, QByteArray>> &files)
    {
        QByteArray z, cd;
        for (const auto &f : files) {
            const quint32 local = quint32(z.size());
            le32(z, 0x04034b50);
            le16(z, 20);
            le16(z, 0);
            le16(z, 0);
            le16(z, 0);
            le16(z, 0);
            le32(z, crc32(f.second));
            le32(z, quint32(f.second.size()));
            le32(z, quint32(f.second.size()));
            le16(z, quint16(f.first.size()));
            le16(z, 0);
            z += f.first + f.second;
            le32(cd, 0x02014b50);
            le16(cd, 20);
            le16(cd, 20);
            le16(cd, 0);
            le16(cd, 0);
            le16(cd, 0);
            le16(cd, 0);
            le32(cd, crc32(f.second));
            le32(cd, quint32(f.second.size()));
            le32(cd, quint32(f.second.size()));
            le16(cd, quint16(f.first.size()));
            le16(cd, 0);
            le16(cd, 0);
            le16(cd, 0);
            le16(cd, 0);
            le32(cd, 0);
            le32(cd, local);
            cd += f.first;
        }
        const quint32 at = quint32(z.size());
        z += cd;
        le32(z, 0x06054b50);
        le16(z, 0);
        le16(z, 0);
        le16(z, quint16(files.size()));
        le16(z, quint16(files.size()));
        le32(z, quint32(cd.size()));
        le32(z, at);
        le16(z, 0);
        return z;
    }
    static QString sha(const QByteArray &b)
    {
        return "sha256:" + QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex();
    }

private slots:
    void extractsArchivesSafely()
    {
        const QByteArray skill = "---\nname: a\ndescription: A.\n---\nBody\n";
        const QByteArray big(70000, 'x'); // spans two stored blocks
        QByteArray tar = tarEntry("SKILL.md", skill) + tarEntry("refs/", "", '5') +
                         tarEntry("refs/b.md", big) + QByteArray(1024, '\0');
        QList<QPair<QString, QByteArray>> files;
        QString err;
        QVERIFY2(extractArchive(gzip(tar), &files, &err), qPrintable(err));
        QCOMPARE(files.size(), 2);
        QCOMPARE(files[0].first, QString("SKILL.md"));
        QCOMPARE(files[0].second, skill);
        QCOMPARE(files[1].first, QString("refs/b.md"));
        QCOMPARE(files[1].second, big);

        QVERIFY(extractArchive(zipStored({{"SKILL.md", skill}, {"x/y.txt", "y"}}), &files, &err));
        QCOMPARE(files.size(), 2);
        QCOMPARE(files[1].first, QString("x/y.txt"));

        // Unsafe: traversal, links, absolute paths; limits; garbage.
        QVERIFY(!extractArchive(gzip(tarEntry("../evil", "x")), &files, &err));
        QVERIFY(!extractArchive(gzip(tarEntry("l", "", '2')), &files, &err));
        QVERIFY(!extractArchive(zipStored({{"/abs", "x"}}), &files, &err));
        ArchiveLimits small;
        small.maxFiles = 1;
        QVERIFY(!extractArchive(zipStored({{"a", "1"}, {"b", "2"}}), &files, &err, small));
        QVERIFY(!extractArchive("not an archive", &files, &err));
        QVERIFY(!err.isEmpty());
        QByteArray broken = gzip(tar);
        broken.chop(20);
        QVERIFY(!extractArchive(broken, &files, &err));
    }

    void parsesSiteIndexes()
    {
        const QUrl idx("https://ex.com/.well-known/skills/index.json");
        // 0.1.0
        auto v1 = SkillInstaller::parseSiteIndex(
            R"({"skills":[{"name":"pdf","description":"PDFs.","files":["SKILL.md","r/a.md"]}]})",
            idx, ".well-known/skills");
        QCOMPARE(v1.size(), 1);
        QCOMPARE(v1[0].folder, QString("https://ex.com/.well-known/skills/pdf"));
        QCOMPARE(v1[0].files, QStringList({"SKILL.md", "r/a.md"}));
        // One bad entry spoils a 0.1.0 index; no SKILL.md, traversal, bad names.
        QVERIFY(
            SkillInstaller::parseSiteIndex(
                R"({"skills":[{"name":"ok","description":"d","files":["SKILL.md"]},{"name":"x","description":"d","files":["../a","SKILL.md"]}]})",
                idx, ".well-known/skills")
                .isEmpty());
        QVERIFY(SkillInstaller::parseSiteIndex(
                    R"({"skills":[{"name":"x","description":"d","files":["a.md"]}]})", idx,
                    ".well-known/skills")
                    .isEmpty());
        QVERIFY(SkillInstaller::parseSiteIndex(
                    R"({"skills":[{"name":"Bad_Name","description":"d","files":["SKILL.md"]}]})",
                    idx, ".well-known/skills")
                    .isEmpty());
        QVERIFY(SkillInstaller::parseSiteIndex("<!DOCTYPE html><html>", idx, ".well-known/skills")
                    .isEmpty());
        // 0.2.0: relative URLs resolve against the index; bad entries are skipped.
        const QString d = "sha256:" + QString(64, 'a');
        const QByteArray v2json =
            QJsonDocument(
                QJsonObject{
                    {"$schema", "https://schemas.agentskills.io/discovery/0.2.0/schema.json"},
                    {"skills", QJsonArray{QJsonObject{{"name", "a"},
                                                      {"type", "archive"},
                                                      {"description", "A"},
                                                      {"url", "a.tar.gz"},
                                                      {"digest", d}},
                                          QJsonObject{{"name", "b"},
                                                      {"type", "skill-md"},
                                                      {"description", "B"},
                                                      {"url", "https://cdn.ex.com/b.md"},
                                                      {"digest", d}},
                                          QJsonObject{{"name", "c"},
                                                      {"type", "archive"},
                                                      {"description", "C"},
                                                      {"url", "http://ex.com/c.zip"},
                                                      {"digest", d}},
                                          QJsonObject{{"name", "e"},
                                                      {"type", "other"},
                                                      {"description", "E"},
                                                      {"url", "e"},
                                                      {"digest", d}},
                                          QJsonObject{{"name", "f"},
                                                      {"type", "archive"},
                                                      {"description", "F"},
                                                      {"url", "f"},
                                                      {"digest", "md5:1"}}}}})
                .toJson();
        auto v2 = SkillInstaller::parseSiteIndex(
            v2json, QUrl("https://ex.com/.well-known/agent-skills/index.json"),
            ".well-known/agent-skills");
        QCOMPARE(v2.size(), 2); // c: http artifact from an https index
        QCOMPARE(v2[0].url, QString("https://ex.com/.well-known/agent-skills/a.tar.gz"));
        QCOMPARE(v2[1].type, QString("skill-md"));
        // An unknown schema is not read.
        QVERIFY(SkillInstaller::parseSiteIndex(R"({"$schema":"x","skills":[]})", idx,
                                               ".well-known/skills")
                    .isEmpty());
    }

    void installsFromSiteFileList()
    {
        FakeHttpServer server;
        QNetworkAccessManager nam;
        QTemporaryDir dir;
        SkillInstaller inst(&nam, dir.filePath("skills"));
        // agent-skills answers with an HTML page (like real sites), skills/ has the index.
        server.enqueue({200, {{"Content-Type", "text/html"}}, "<!DOCTYPE html><html></html>"});
        server.enqueue(text(
            R"({"skills":[{"name":"pdf","description":"PDFs.","files":["SKILL.md","r/a.md"]}]})"));
        server.enqueue(text("---\nname: pdf\ndescription: PDFs.\n---\nUse it.\n"));
        SkillPackage p = run(inst, server.baseUrl());
        QVERIFY2(p.ok(), qPrintable(p.error));
        QCOMPARE(p.name, QString("pdf"));
        QCOMPARE(p.listing.size(), 2);
        QCOMPARE(server.requests()[0].path, QByteArray("/.well-known/agent-skills/index.json"));
        QCOMPARE(server.requests()[1].path, QByteArray("/.well-known/skills/index.json"));
        QCOMPARE(server.requests()[2].path, QByteArray("/.well-known/skills/pdf/SKILL.md"));
        server.enqueue(text("Ref."));
        bool fetched = false;
        inst.fetch(p, {}, [&](const SkillPackage &full) {
            p = full;
            fetched = true;
        });
        QVERIFY(QTest::qWaitFor([&] { return fetched; }, 10000));
        QVERIFY2(p.error.isEmpty() && p.complete(), qPrintable(p.error));
        QCOMPARE(server.requests()[3].path, QByteArray("/.well-known/skills/pdf/r/a.md"));
        QString err;
        const QString installed = SkillInstaller::writePackage(dir.filePath("skills"), p, &err);
        QVERIFY2(!installed.isEmpty(), qPrintable(err));
        QVERIFY(QFile::exists(installed + "/r/a.md"));
    }

    void installsSiteArchivesAndChecksDigest()
    {
        const QByteArray skill = "---\nname: deploy\ndescription: Deploys.\n---\nGo.\n";
        const QByteArray archive =
            gzip(tarEntry("SKILL.md", skill) + tarEntry("scripts/run.sh", "echo") +
                 QByteArray(1024, '\0'));
        auto index = [&](const QString &digest) {
            return json(QJsonObject{
                {"$schema", "https://schemas.agentskills.io/discovery/0.2.0/schema.json"},
                {"skills", QJsonArray{QJsonObject{{"name", "deploy"},
                                                  {"type", "archive"},
                                                  {"description", "Deploys."},
                                                  {"url", "deploy.tar.gz"},
                                                  {"digest", digest}},
                                      QJsonObject{{"name", "other"},
                                                  {"type", "skill-md"},
                                                  {"description", "Other."},
                                                  {"url", "other.md"},
                                                  {"digest", digest}}}}});
        };
        FakeHttpServer server;
        QNetworkAccessManager nam;
        QTemporaryDir dir;
        SkillInstaller inst(&nam, dir.filePath("skills"));
        // Two skills and none named: a choice.
        server.enqueue(index(sha(archive)));
        SkillPackage p = run(inst, server.baseUrl());
        QCOMPARE(p.choices.size(), 2);
        QCOMPARE(p.choices[0].first, QString("deploy"));

        server.enqueue(index(sha(archive)));
        server.enqueue({200, {{"Content-Type", "application/gzip"}}, archive});
        p = run(inst, server.baseUrl() + " --skill deploy");
        QVERIFY2(p.ok(), qPrintable(p.error));
        QVERIFY(p.complete());
        QCOMPARE(p.name, QString("deploy"));
        QCOMPARE(p.listing.size(), 2);
        QCOMPARE(server.requests().last().path,
                 QByteArray("/.well-known/agent-skills/deploy.tar.gz"));
        QString err;
        QVERIFY(!SkillInstaller::writePackage(dir.filePath("skills"), p, &err).isEmpty());

        // A tampered download is refused.
        server.enqueue(index(sha("something else")));
        server.enqueue({200, {}, archive});
        p = run(inst, server.baseUrl() + " --skill deploy");
        QVERIFY(p.error.contains("checksum"));
        // A site without an index says so.
        for (int i = 0; i < 2; ++i)
            server.enqueue({404, {}, "no"});
        p = run(inst, server.baseUrl());
        QVERIFY(!p.error.isEmpty());
    }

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
        // Sites with a well-known index.
        s = SkillSource::parse("https://skills.sh/site/uizze.sh/ui-taste");
        QVERIFY(s.error.isEmpty());
        QCOMPARE(s.site, QString("https://uizze.sh"));
        QCOMPARE(s.skill, QString("ui-taste"));
        s = SkillSource::parse("https://skills.sh/p/frontend");
        QCOMPARE(s.site, QString("https://skills.sh/p/frontend"));
        s = SkillSource::parse("npx skills add https://example.com/docs/ --skill x");
        QCOMPARE(s.site, QString("https://example.com/docs"));
        QCOMPARE(s.skill, QString("x"));
        s = SkillSource::parse("https://example.com/.well-known/agent-skills/index.json");
        QCOMPARE(s.site, QString("https://example.com"));
        QVERIFY(!SkillSource::parse("https://gitlab.com/o/r").error.isEmpty());
        QVERIFY(!SkillSource::parse("ftp://example.com/x").error.isEmpty());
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
