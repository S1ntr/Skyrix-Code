#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include "core/AgentDefs.h"
#include "core/Hooks.h"
#include "core/Plugins.h"
#include "core/Skills.h"
#include "core/SlashCommands.h"
#include "mcp/McpConfig.h"

using namespace skyrix;

namespace {
void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

// A plugin with every default component.
void makePlugin(const QString &root, const QByteArray &manifest = {})
{
    if (!manifest.isEmpty())
        write(root + "/.claude-plugin/plugin.json", manifest);
    write(root + "/skills/checklist/SKILL.md",
          "---\nname: checklist\ndescription: A checklist.\n---\nRead ${CLAUDE_PLUGIN_ROOT}/x\n");
    write(root + "/commands/review.md",
          "---\ndescription: Review it\n---\nReview $ARGUMENTS in ${CLAUDE_PLUGIN_ROOT}\n");
    write(root + "/commands/git/commit.md", "Commit.\n");
    write(root + "/agents/reviewer.md",
          "---\nname: reviewer\ndescription: Reviews.\n---\nYou review.\n");
    write(root + "/hooks/hooks.json",
          "{\"hooks\": {\"PostToolUse\": [{\"matcher\": \"Edit\", \"hooks\": [{\"type\": "
          "\"command\", \"command\": \"\\\"${CLAUDE_PLUGIN_ROOT}\\\"/fmt.sh\"}]}]}}");
    write(root + "/.mcp.json", "{\"mcpServers\": {\"db\": {\"command\": \"node\", \"args\": "
                               "[\"${CLAUDE_PLUGIN_ROOT}/server.js\"]}}}");
}

bool git(const QString &dir, const QStringList &args)
{
    QProcess p;
    p.setWorkingDirectory(dir);
    p.start("git", args);
    return p.waitForFinished(30000) && p.exitCode() == 0;
}
} // namespace

class TestPlugins : public QObject {
    Q_OBJECT
private slots:
    void readsDefaultLayout()
    {
        QTemporaryDir tmp;
        const QString root = tmp.filePath("kit");
        makePlugin(
            root,
            "{\"name\": \"Review Kit\", \"version\": \"1.2.0\", \"author\": {\"name\": \"Ann\"}}");
        const Plugin p = readPlugin(root);
        QVERIFY2(p.error.isEmpty(), qPrintable(p.error));
        QCOMPARE(p.name, QString("review-kit"));
        QCOMPARE(p.displayName, QString("Review Kit"));
        QCOMPARE(p.author, QString("Ann"));
        QCOMPARE(pluginSkillDirs(p).size(), 1);
        QCOMPARE(p.commands.size(), 2);
        QStringList names;
        for (const auto &c : p.commands)
            names << c.name;
        names.sort();
        QCOMPARE(names, QStringList({"review-kit:git:commit", "review-kit:review"}));
        QCOMPARE(p.agentFiles.size(), 1);
        QVERIFY(p.hooks.contains("PostToolUse"));
        QVERIFY(p.mcpServers.contains("db"));
        QVERIFY(expandPluginVars("${CLAUDE_PLUGIN_ROOT}/a", p)
                    .startsWith(QDir::toNativeSeparators(p.dir)));

        // No manifest: named after its folder.
        QCOMPARE(readPlugin(root + "/skills").name, QString("skills"));
        // A broken manifest is an error, not a silent default.
        write(tmp.filePath("bad/.claude-plugin/plugin.json"), "{nope");
        QVERIFY(!readPlugin(tmp.filePath("bad")).error.isEmpty());
    }

    void manifestPathsReplaceOrAdd()
    {
        QTemporaryDir tmp;
        const QString root = tmp.filePath("p");
        makePlugin(root,
                   "{\"name\": \"p\", \"commands\": {\"about\": {\"content\": \"About it.\", "
                   "\"description\": \"What it is\"}, \"st\": {\"source\": "
                   "\"./extra/status.md\"}}, \"agents\": [\"./extra/agent.md\"], \"skills\": "
                   "[\"./more/\", \"../outside\"], \"hooks\": {\"Stop\": [{\"hooks\": [{\"type\": "
                   "\"command\", \"command\": \"echo stop\"}]}]}, \"mcpServers\": {\"web\": "
                   "{\"type\": \"http\", \"url\": \"https://x.example/mcp\"}}}");
        write(root + "/extra/status.md", "Status.\n");
        write(root + "/extra/agent.md", "---\nname: helper\ndescription: Helps.\n---\nHelp.\n");
        write(root + "/more/one/SKILL.md", "---\nname: one\ndescription: One.\n---\n");
        const Plugin p = readPlugin(root);
        // commands/agents: the manifest replaces the default folders.
        QCOMPARE(p.commands.size(), 2);
        QCOMPARE(p.agentFiles.size(), 1);
        QVERIFY(p.agentFiles.first().endsWith("extra/agent.md"));
        // skills add to the default; a path out of the plugin is refused with a warning.
        QCOMPARE(pluginSkillDirs(p).size(), 2);
        QVERIFY(!p.warnings.isEmpty());
        // hooks and servers merge.
        QVERIFY(p.hooks.contains("PostToolUse") && p.hooks.contains("Stop"));
        QVERIFY(p.mcpServers.contains("db") && p.mcpServers.contains("web"));
    }

    void marketplaces()
    {
        const QJsonObject m =
            QJsonDocument::fromJson(
                "{\"metadata\": {\"pluginRoot\": \"./plugins\"}, \"plugins\": [ {\"name\": "
                "\"local\", \"source\": \"./plugins/local\", \"description\": \"Here\"}, "
                "{\"name\": \"short\", \"source\": \"short\"}, {\"name\": \"gh\", \"source\": "
                "{\"source\": \"github\", \"repo\": \"o/r\", \"ref\": \"v1\"}}, {\"name\": "
                "\"sub\", \"source\": {\"source\": \"git-subdir\", \"url\": \"o/mono\", \"path\": "
                "\"tools/x\"}}, {\"name\": \"npm\", \"source\": {\"source\": \"npm\", \"package\": "
                "\"x\"}}, {\"name\": \"evil\", \"source\": \"./../up\"}]}")
                .object();
        const auto e = parseMarketplace(m);
        QCOMPARE(e.size(), 5); // "evil" leaves the repository
        QCOMPARE(e[0].name, QString("gh"));
        QCOMPARE(e[0].gitUrl, QString("https://github.com/o/r.git"));
        QCOMPARE(e[0].ref, QString("v1"));
        QCOMPARE(e[1].path, QString("plugins/local"));
        QVERIFY(!e[2].unsupported.isEmpty()); // npm
        QCOMPARE(e[3].path, QString("plugins/short"));
        QCOMPARE(e[4].gitPath, QString("tools/x"));
        QCOMPARE(gitCloneUrl("https://github.com/o/r/tree/main/x"),
                 QString("https://github.com/o/r.git"));
        QCOMPARE(gitCloneUrl("https://gitlab.com/o/r.git"), QString("https://gitlab.com/o/r.git"));
    }

    // An installed, enabled plugin's parts join the user's own; switched off they go.
    void joinsEverything()
    {
        QTemporaryDir tmp;
        const QString plugins = tmp.filePath("home/plugins");
        makePlugin(plugins + "/kit", "{\"name\": \"kit\"}");
        setPluginsDir(plugins);
        QCOMPARE(installedPlugins().size(), 1);

        bool found = false;
        for (const SlashCommand &c : slashCommands({}, tmp.filePath("none"))) {
            if (c.name == "kit:review") {
                found = true;
                QCOMPARE(c.scope, QString("plugin"));
                QCOMPARE(c.description, QString("Review it"));
                QVERIFY(c.body.contains(QDir::toNativeSeparators(plugins + "/kit")));
            }
        }
        QVERIFY(found);
        QVERIFY(findAgent("kit:reviewer", {}, tmp.filePath("none")).has_value());
        SkillCatalog cat(tmp.filePath("none"), {});
        QVERIFY(cat.find("checklist", {}).has_value());
        QCOMPARE(cat.find("checklist", {})->scope, QString("plugin"));

        const QList<HookCommand> hooks = loadHooks({}, {});
        QCOMPARE(hooks.size(), 1);
        QCOMPARE(hooks[0].scope, QString("plugin"));
        QVERIFY(hooks[0].command.contains(QDir::toNativeSeparators(plugins + "/kit")));
        QVERIFY(hooks[0].env.contains("CLAUDE_PLUGIN_ROOT"));
        QVERIFY(hooksSettingsForCli(hooks, {}).isEmpty()); // the CLI gets the plugin itself

        const QList<McpServerConfig> servers = loadMcpServers({}, {});
        QCOMPARE(servers.size(), 1);
        QCOMPARE(servers[0].scope, QString("plugin"));
        QVERIFY(servers[0].args.first().startsWith(QDir::toNativeSeparators(plugins + "/kit")));
        QVERIFY(userMcpServersForCli(servers).isEmpty());

        setPluginEnabled("kit", false);
        QVERIFY(enabledPlugins().isEmpty());
        QVERIFY(!findAgent("kit:reviewer", {}, tmp.filePath("none")).has_value());
        QVERIFY(loadHooks({}, {}).isEmpty());
        QVERIFY(QFile::exists(tmp.filePath("home/plugins.json")));
        setPluginEnabled("kit", true);
        QCOMPARE(enabledPlugins().size(), 1);
        setPluginsDir({});
    }

    // From a git repository: a marketplace with a plugin in a folder; installed, updated,
    // removed.
    void installsFromGit()
    {
        if (QProcess::execute("git", {"--version"}) != 0)
            QSKIP("git is not installed");
        QTemporaryDir tmp;
        const QString repo = tmp.filePath("repo");
        makePlugin(repo + "/plugins/kit", "{\"name\": \"kit\", \"version\": \"1.0.0\"}");
        write(
            repo + "/.claude-plugin/marketplace.json",
            "{\"name\": \"m\", \"plugins\": [{\"name\": \"kit\", \"source\": \"./plugins/kit\"}]}");
        QVERIFY(git(repo, {"init", "-q"}));
        QVERIFY(git(repo, {"-c", "user.email=t@t", "-c", "user.name=t", "add", "."}));
        QVERIFY(
            git(repo, {"-c", "user.email=t@t", "-c", "user.name=t", "commit", "-q", "-m", "x"}));
        const QString url = QUrl::fromLocalFile(repo).toString();
        setPluginsDir(tmp.filePath("home/plugins"));

        PluginInstaller inst;
        PluginInstaller::Preview pv;
        bool done = false;
        inst.preview(url, [&](const PluginInstaller::Preview &p) {
            pv = p;
            done = true;
        });
        QVERIFY(QTest::qWaitFor([&] { return done; }, 60000));
        QVERIFY2(pv.error.isEmpty(), qPrintable(pv.error));
        QCOMPARE(pv.choices.size(), 1);
        done = false;
        inst.choose("kit", [&](const PluginInstaller::Preview &p) {
            pv = p;
            done = true;
        });
        QVERIFY(QTest::qWaitFor([&] { return done; }, 60000));
        QVERIFY2(pv.ok(), qPrintable(pv.error));
        QCOMPARE(pv.plugin.version, QString("1.0.0"));
        QString error;
        QCOMPARE(inst.install(&error), QString("kit"));
        QVERIFY(QFile::exists(tmp.filePath("home/plugins/kit/.claude-plugin/plugin.json")));
        QVERIFY(QFile::exists(tmp.filePath("home/plugins/kit/.skyrix-plugin.json")));
        // Only the plugin itself is left: no clone, no .git.
        QCOMPARE(QDir(tmp.filePath("home/plugins"))
                     .entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList({"kit"}));
        QCOMPARE(installedPlugins().size(), 1);
        QCOMPARE(installedPlugins().first().source, url + "#plugins/kit");

        // A new version upstream: update brings it in.
        write(repo + "/plugins/kit/.claude-plugin/plugin.json",
              "{\"name\": \"kit\", \"version\": \"1.1.0\"}");
        QVERIFY(git(repo, {"-c", "user.email=t@t", "-c", "user.name=t", "commit", "-qam", "y"}));
        QString updateError = "pending";
        inst.update("kit", [&](const QString &e) { updateError = e; });
        QVERIFY(QTest::qWaitFor([&] { return updateError != "pending"; }, 60000));
        QVERIFY2(updateError.isEmpty(), qPrintable(updateError));
        QCOMPARE(installedPlugins().first().version, QString("1.1.0"));

        QVERIFY(PluginInstaller::remove("kit", &error));
        QVERIFY(installedPlugins().isEmpty());
        QVERIFY(!PluginInstaller::remove("../x", &error));

        // Not a plugin, and a repository that does not exist.
        done = false;
        inst.preview(QUrl::fromLocalFile(tmp.filePath("nothing")).toString(),
                     [&](const PluginInstaller::Preview &p) {
                         pv = p;
                         done = true;
                     });
        QVERIFY(QTest::qWaitFor([&] { return done; }, 60000));
        QVERIFY(!pv.error.isEmpty());
        setPluginsDir({});
    }
};

QTEST_GUILESS_MAIN(TestPlugins)
#include "test_plugins.moc"
