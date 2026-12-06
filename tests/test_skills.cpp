#include <QTemporaryDir>
#include <QtTest>

#include "core/Skills.h"
#include "tools/SkillTool.h"

using namespace skyrix;

class TestSkills : public QObject {
    Q_OBJECT

    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    static QByteArray skillMd(const char *name, const char *description,
                              const char *body = "Do it.")
    {
        return QByteArray("---\nname: ") + name + "\ndescription: " + description + "\n---\n" +
               body + "\n";
    }

private slots:
    void parsesFrontmatter()
    {
        const SkillDoc d = parseSkillMd(QStringLiteral(
            "---\r\nname: pdf-tools\r\ndescription: >\r\n  Works with PDFs.\r\n  Use when a PDF is "
            "mentioned.\r\nlicense: \"Apache-2.0\"\r\nmetadata:\r\n  author: someone\r\n  version: "
            "'1.0'\r\n"
            "allowed-tools: Read Bash(git:*)  # experimental\r\n---\r\n# PDF\r\n\r\nSteps.\r\n"));
        QVERIFY2(d.error.isEmpty(), qPrintable(d.error));
        QCOMPARE(d.meta.value("name"), QString("pdf-tools"));
        QCOMPARE(d.meta.value("description"),
                 QString("Works with PDFs. Use when a PDF is mentioned."));
        QCOMPARE(d.meta.value("license"), QString("Apache-2.0"));
        QCOMPARE(d.meta.value("metadata.author"), QString("someone"));
        QCOMPARE(d.meta.value("metadata.version"), QString("1.0"));
        QCOMPARE(d.meta.value("allowed-tools"), QString("Read Bash(git:*)"));
        QCOMPARE(d.body, QString("# PDF\n\nSteps."));

        const SkillDoc literal =
            parseSkillMd("---\nname: a\ndescription: |\n  line one\n  line two\n---\n");
        QCOMPARE(literal.meta.value("description"), QString("line one\nline two"));

        QVERIFY(!parseSkillMd("# no frontmatter").error.isEmpty());
        QVERIFY(!parseSkillMd("---\nname: x\n").error.isEmpty());          // not closed
        QVERIFY(!parseSkillMd("---\nname: x\n---\nbody").error.isEmpty()); // no description

        QVERIFY(validSkillName("pdf-tools"));
        QVERIFY(!validSkillName("PDF"));
        QVERIFY(!validSkillName("-pdf"));
        QVERIFY(!validSkillName("pdf--x"));
        QVERIFY(!validSkillName(QString(65, QLatin1Char('a'))));
    }

    void discoversWithPriority()
    {
        QTemporaryDir dir;
        const QString project = dir.filePath("proj"), user = dir.filePath("user"),
                      builtin = dir.filePath("builtin");
        write(project + "/.skyrix/skills/review/SKILL.md",
              skillMd("review", "Project review rules."));
        write(user + "/review/SKILL.md", skillMd("review", "My review rules."));
        write(user + "/commit/SKILL.md", skillMd("commit", "Write commit messages."));
        write(builtin + "/commit/SKILL.md", skillMd("commit", "Built-in commits."));
        write(builtin + "/tests/SKILL.md", skillMd("tests", "Write tests."));
        write(builtin + "/broken/SKILL.md", "no frontmatter");
        write(project + "/.claude/skills/deploy/SKILL.md", skillMd("deploy", "Deploy steps."));

        SkillCatalog cat(user, builtin);
        const QList<SkillInfo> all = cat.skills(project);
        auto get = [&](const QString &name, const QString &scope) {
            for (const SkillInfo &s : all)
                if (s.name == name && s.scope == scope)
                    return s;
            return SkillInfo{};
        };
        QVERIFY(!get("review", "project").shadowed);
        QVERIFY(get("review", "user").shadowed);
        QVERIFY(!get("commit", "user").shadowed);
        QVERIFY(get("commit", "builtin").shadowed);
        QVERIFY(get("deploy", "project").name.isEmpty()); // other tools' folders: not Skyrix's
        QCOMPARE(cat.find("review", project)->description, QString("Project review rules."));

        // The prompt lists usable skills by name, sorted; broken and shadowed ones are left out.
        cat.setDisabled({"tests"});
        const QString prompt = cat.promptSection(project);
        QVERIFY(prompt.contains("- commit: Write commit messages."));
        QVERIFY(prompt.contains("- review: Project review rules."));
        QVERIFY(!prompt.contains("Built-in commits"));
        QVERIFY(!prompt.contains("- tests:"));
        QVERIFY(!prompt.contains("- deploy"));
        QVERIFY(prompt.indexOf("- deploy") < prompt.indexOf("- review"));
        QVERIFY(
            SkillCatalog(dir.filePath("none"), dir.filePath("none")).promptSection({}).isEmpty());
    }

    void loadsSkillsAndFiles()
    {
        QTemporaryDir dir;
        const QString user = dir.filePath("user");
        write(user + "/pdf/SKILL.md", skillMd("pdf", "PDFs.", "See references/forms.md."));
        write(user + "/pdf/references/forms.md", "Forms help.");
        write(user + "/pdf/scripts/run.bin", QByteArray("a\0b", 3));
        write(dir.filePath("secret.txt"), "secret");
        SkillCatalog cat(user, {});

        QString err;
        const QString md = cat.load("PDF", {}, {}, &err); // names match case-insensitively
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QVERIFY(md.startsWith("<skill name=\"pdf\""));
        QVERIFY(md.contains("See references/forms.md."));
        QVERIFY(md.contains("- references/forms.md"));
        QVERIFY(md.contains("- scripts/run.bin"));

        QCOMPARE(cat.load("pdf", "references/forms.md", {}, &err), QString("Forms help."));
        err.clear();
        QVERIFY(cat.load("pdf", "../../secret.txt", {}, &err).isEmpty());
        QVERIFY(!err.isEmpty());
        err.clear();
        QVERIFY(cat.load("pdf", "scripts/run.bin", {}, &err).isEmpty());
        QVERIFY(err.contains("binary"));
        err.clear();
        QVERIFY(cat.load("nope", {}, {}, &err).isEmpty());
        QVERIFY(!err.isEmpty());

        // The tool: transcript title, result, errors.
        SkillTool tool([&cat] { return &cat; });
        QCOMPARE(tool.title({{"name", "pdf"}}), QString("Loaded skill pdf"));
        QCOMPARE(tool.title({{"name", "pdf"}, {"file", "references/forms.md"}}),
                 QString("Read references/forms.md from skill pdf"));
        QCOMPARE(tool.kind(), ToolKind::Read);
        const ToolResult ok = tool.run({{"name", "pdf"}}, {});
        QVERIFY(!ok.isError && ok.content.contains("See references"));
        QVERIFY(tool.run({{"name", "nope"}}, {}).isError);
        cat.setDisabled({"pdf"});
        QVERIFY(tool.run({{"name", "pdf"}}, {}).isError);
    }

    void writesClaudeCodePlugin()
    {
        QTemporaryDir dir;
        const QString project = dir.filePath("proj"), user = dir.filePath("user");
        write(user + "/pdf/SKILL.md", skillMd("pdf", "PDFs."));
        write(user + "/pdf/references/a.md", "A");
        write(user + "/pdf/.skyrix-source.json", "{}");
        write(user + "/off/SKILL.md", skillMd("off", "Disabled."));
        write(project + "/.skyrix/skills/team/SKILL.md", skillMd("team", "Team rules."));
        write(project + "/.claude/skills/own/SKILL.md",
              skillMd("own", "Claude Code reads it itself."));
        SkillCatalog cat(user, {});
        cat.setDisabled({"off"});
        const QString plugin = dir.filePath("plugin");
        write(plugin + "/skills/stale/SKILL.md", "old");
        QVERIFY(cat.writePlugin(project, plugin));
        QVERIFY(QFile::exists(plugin + "/.claude-plugin/plugin.json"));
        QVERIFY(QFile::exists(plugin + "/skills/pdf/SKILL.md"));
        QVERIFY(QFile::exists(plugin + "/skills/pdf/references/a.md"));
        QVERIFY(!QFile::exists(plugin + "/skills/pdf/.skyrix-source.json"));
        QVERIFY(QFile::exists(plugin + "/skills/team/SKILL.md"));
        QVERIFY(!QFile::exists(plugin + "/skills/off/SKILL.md"));
        QVERIFY(!QFile::exists(plugin + "/skills/own/SKILL.md"));
        QVERIFY(!QFile::exists(plugin + "/skills/stale/SKILL.md"));
    }
};

QTEST_GUILESS_MAIN(TestSkills)
#include "test_skills.moc"
