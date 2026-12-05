#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include "core/AgentDefs.h"

using namespace skyrix;

class TestAgentDefs : public QObject {
    Q_OBJECT

    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }

private slots:
    void parsesClaudeCodeFormat()
    {
        const auto d = parseAgentFile(
            "---\r\nname: code-reviewer\r\ndescription: Reviews a diff. Use after a change.\r\n"
            "tools: Read, Grep, Glob\r\nmodel: sonnet\r\ncolor: blue\r\n---\r\n"
            "You are a senior reviewer.\r\n",
            "file-name");
        QVERIFY(d);
        QCOMPARE(d->name, QStringLiteral("code-reviewer"));
        QCOMPARE(d->description, QStringLiteral("Reviews a diff. Use after a change."));
        QCOMPARE(d->tools, QStringList({"Read", "Grep", "Glob"}));
        QCOMPARE(d->model, QStringLiteral("sonnet"));
        QCOMPARE(d->prompt, QStringLiteral("You are a senior reviewer."));
    }

    void inheritAndAllToolsAreEmpty()
    {
        const auto d = parseAgentFile(
            "---\nname: helper\ndescription: Helps.\ntools: \"*\"\nmodel: inherit\n---\nHi", "x");
        QVERIFY(d);
        QVERIFY(d->tools.isEmpty());
        QVERIFY(d->model.isEmpty());
    }

    void rejectsWithoutDescription()
    {
        QVERIFY(!parseAgentFile("---\nname: x\n---\nbody", "x"));
        QVERIFY(!parseAgentFile("no front matter", "x"));
        QVERIFY(!parseAgentFile("---\nname: Bad Name!\ndescription: d\n---\n", "x"));
    }

    void projectWinsThenUserThenBuiltIn()
    {
        QTemporaryDir project, user;
        write(project.filePath(".skyrix/agents/reviewer.md"),
              "---\nname: reviewer\ndescription: Skyrix one.\n---\nA");
        write(project.filePath(".claude/agents/reviewer.md"),
              "---\nname: reviewer\ndescription: Claude one.\n---\nB");
        write(project.filePath(".claude/agents/tester.md"),
              "---\nname: tester\ndescription: Runs tests.\n---\nC");
        write(user.filePath("explore.md"), "---\nname: explore\ndescription: Mine.\n---\nD");
        const QList<AgentDef> all = agentDefinitions(project.path(), user.path());
        QStringList names;
        for (const AgentDef &d : all)
            names << d.name;
        QCOMPARE(names, QStringList({"reviewer", "tester", "explore", "general-purpose"}));
        QCOMPARE(all[0].description, QStringLiteral("Skyrix one."));
        QCOMPARE(all[2].scope, QStringLiteral("user")); // shadows the built-in explore
        QCOMPARE(findAgent("General-Purpose", project.path(), user.path())->scope,
                 QStringLiteral("builtin"));
        QVERIFY(!findAgent("nope", project.path(), user.path()));
    }

    void mapsClaudeCodeToolNames()
    {
        QCOMPARE(nativeToolNames({"Read", "Bash", "Edit", "MultiEdit", "mcp__github__x"}),
                 QStringList({"read_file", "shell", "shell_output", "shell_kill", "edit_file",
                              "mcp__github__x"}));
        QVERIFY(nativeToolNames({}).isEmpty());
    }

    void claudeCodeGetsOnlyWhatItDoesNotRead()
    {
        QTemporaryDir project, user;
        write(
            project.filePath(".skyrix/agents/reviewer.md"),
            "---\nname: reviewer\ndescription: Reviews.\ntools: Read, Grep\nmodel: sonnet\n---\nR");
        write(project.filePath(".claude/agents/tester.md"),
              "---\nname: tester\ndescription: Tests.\n---\nT");
        write(user.filePath("helper.md"),
              "---\nname: helper\ndescription: Helps.\ntools: read_file\n---\nH");
        const QJsonObject o =
            QJsonDocument::fromJson(claudeAgentsJson(agentDefinitions(project.path(), user.path())))
                .object();
        QCOMPARE(o.keys(), QStringList({"helper", "reviewer"})); // not tester, no built-ins
        QCOMPARE(o["reviewer"].toObject()["tools"].toArray().size(), 2);
        QCOMPARE(o["reviewer"].toObject()["model"].toString(), QStringLiteral("sonnet"));
        QCOMPARE(o["reviewer"].toObject()["prompt"].toString(), QStringLiteral("R"));
        QVERIFY(!o["helper"].toObject().contains("tools")); // native names: all of its tools
        QVERIFY(claudeAgentsJson(agentDefinitions({}, {})).isEmpty());
    }

    void promptListsAgents()
    {
        const QString s = agentsPromptSection(agentDefinitions({}, {}));
        QVERIFY(s.contains("- general-purpose: "));
        QVERIFY(s.contains("- explore: "));
        QVERIFY(s.contains("in parallel"));
    }
};

QTEST_GUILESS_MAIN(TestAgentDefs)
#include "test_agentdefs.moc"
