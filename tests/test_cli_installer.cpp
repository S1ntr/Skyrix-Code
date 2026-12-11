#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "core/CliInstaller.h"

using namespace skyrix;

// Install plans are checked against a made-up system; the runner with harmless commands.
class TestCliInstaller : public QObject {
    Q_OBJECT

    static InstallHost windows(bool withNode)
    {
        InstallHost h;
        h.os = InstallHost::Os::Windows;
        h.home = QStringLiteral("C:/Users/u");
        h.appData = QStringLiteral("C:/Users/u/AppData/Roaming");
        h.localAppData = QStringLiteral("C:/Users/u/AppData/Local");
        h.programFiles = QStringLiteral("C:/Program Files");
        h.winget = QStringLiteral("C:/Users/u/AppData/Local/Microsoft/WindowsApps/winget.exe");
        if (withNode) {
            h.node = QStringLiteral("C:/Program Files/nodejs/node.exe");
            h.npm = QStringLiteral("C:/Program Files/nodejs/npm.cmd");
        }
        return h;
    }
    static InstallHost linux(bool withNode)
    {
        InstallHost h;
        h.os = InstallHost::Os::Linux;
        h.home = QStringLiteral("/home/u");
        if (withNode) {
            h.node = QStringLiteral("/usr/bin/node");
            h.npm = QStringLiteral("/usr/bin/npm");
        }
        return h;
    }

    // A command that prints `text` and ends with `code`.
    static InstallStep say(const QString &text, int code)
    {
#ifdef Q_OS_WIN
        return {QStringLiteral("step"),
                QStringLiteral("cmd.exe"),
                { QStringLiteral("/d"),
                  QStringLiteral("/c"),
                  QStringLiteral("echo %1& exit /b %2").arg(text).arg(code) }};
#else
        return {QStringLiteral("step"),
                QStringLiteral("/bin/sh"),
                {QStringLiteral("-c"), QStringLiteral("echo '%1'; exit %2").arg(text).arg(code)}};
#endif
    }

private slots:
    void claudeUsesTheOfficialScript()
    {
        const InstallPlan w = CliInstaller::plan(QStringLiteral("claude"), windows(false));
        QVERIFY(w.ok());
        QCOMPARE(w.steps.size(), 1);
        QCOMPARE(w.steps[0].program, QStringLiteral("powershell.exe"));
        QVERIFY(w.steps[0].args.last().contains(QStringLiteral("https://claude.ai/install.ps1")));
        QCOMPARE(w.binDirs, QStringList{QStringLiteral("C:/Users/u/.local/bin")});

        const InstallPlan l = CliInstaller::plan(QStringLiteral("claude"), linux(false));
        QVERIFY(l.ok());
        QCOMPARE(l.steps[0].program, QStringLiteral("/bin/bash"));
        QVERIFY(l.steps[0].args.last().contains(QStringLiteral("https://claude.ai/install.sh")));
    }

    void antigravityInstallsToItsOwnFolder()
    {
        const InstallPlan w = CliInstaller::plan(QStringLiteral("antigravity"), windows(false));
        QVERIFY(w.ok());
        QVERIFY(w.steps[0].args.last().contains(
            QStringLiteral("https://antigravity.google/cli/install.ps1")));
        QCOMPARE(w.binDirs, QStringList{QStringLiteral("C:/Users/u/AppData/Local/agy/bin")});
    }

    void npmPackageWithNode()
    {
        const InstallPlan w = CliInstaller::plan(QStringLiteral("codex"), windows(true));
        QVERIFY(w.ok());
        QCOMPARE(w.steps.size(), 1);
        // npm's own script through node, never a batch file through cmd.exe.
        QCOMPARE(w.steps[0].program, QStringLiteral("C:/Program Files/nodejs/node.exe"));
        QCOMPARE(
            w.steps[0].args,
            (QStringList{QStringLiteral("C:/Program Files/nodejs/node_modules/npm/bin/npm-cli.js"),
                         QStringLiteral("install"), QStringLiteral("--global"),
                         QStringLiteral("@openai/codex"),
                         // Its install script runs also where newer npm asks for an allow
                         // list or settings skip scripts.
                         QStringLiteral("--allow-scripts=@openai/codex"),
                         QStringLiteral("--ignore-scripts=false"),
                         QStringLiteral("--foreground-scripts")}));
        QVERIFY(w.binDirs.contains(QStringLiteral("C:/Users/u/AppData/Roaming/npm")));

        const InstallPlan l = CliInstaller::plan(QStringLiteral("gemini"), linux(true));
        QVERIFY(l.ok());
        QCOMPARE(l.steps[0].program, QStringLiteral("/usr/bin/npm"));
        // The user's own prefix: no root needed.
        QVERIFY(l.steps[0].args.contains(QStringLiteral("@google/gemini-cli")));
        QVERIFY(l.steps[0].args.contains(QStringLiteral("/home/u/.local")));
        QVERIFY(l.binDirs.contains(QStringLiteral("/home/u/.local/bin")));
    }

    // npm's shim of a native program (OpenCode): where the program is, also when it is missing.
    void shimTargets()
    {
        QTemporaryDir dir;
        auto write = [&](const QString &name, const QByteArray &text) {
            QDir().mkpath(QFileInfo(dir.filePath(name)).absolutePath());
            QFile f(dir.filePath(name));
            f.open(QIODevice::WriteOnly);
            f.write(text);
            return f.fileName();
        };
        const QString native =
            write("opencode.cmd",
                  "@ECHO off\r\nGOTO start\r\n:find_dp0\r\nSET dp0=%~dp0\r\nEXIT /b\r\n:start\r\n"
                  "SETLOCAL\r\nCALL :find_dp0\r\n"
                  "\"%dp0%\\node_modules\\@opencode\\cli\\bin\\opencode.exe\"   %*\r\n");
        const QString program = dir.path() + "/node_modules/@opencode/cli/bin/opencode.exe";
        QCOMPARE(CliInstaller::shimTarget(native), program);
        // A package run with node, or no shim at all: no program.
        const QString script = write(
            "codex.cmd",
            "@ECHO off\r\nSET dp0=%~dp0\r\n"
            "IF EXIST \"%dp0%\\node.exe\" (\r\n  SET \"_prog=%dp0%\\node.exe\"\r\n) ELSE (\r\n"
            "  SET \"_prog=node\"\r\n)\r\n\"%_prog%\"  "
            "\"%dp0%\\node_modules\\@openai\\codex\\bin\\codex.js\" %*\r\n");
        QCOMPARE(CliInstaller::shimTarget(script), QString());
        QCOMPARE(CliInstaller::shimTarget(dir.filePath("opencode.exe")), QString());

        // The program missing: the package's install script runs again with node, npm's own
        // script given to it for what it fetches.
        InstallHost host = windows(true);
        const QString nodeDir = dir.path() + "/nodejs";
        host.node = write("nodejs/node.exe", "");
        write("nodejs/node_modules/npm/bin/npm-cli.js", "");
        QVERIFY(!CliInstaller::repairPlan(native, host).ok()); // no install script: install again
        const QString postinstall = write("node_modules/@opencode/cli/postinstall.mjs", "");
        const InstallPlan repair = CliInstaller::repairPlan(native, host);
        QVERIFY(repair.ok());
        QCOMPARE(repair.steps.size(), 1);
        QCOMPARE(repair.steps[0].program, host.node);
        QCOMPARE(repair.steps[0].args, QStringList{postinstall});
        QCOMPARE(repair.steps[0].env,
                 QStringList{"npm_execpath=" + QDir::toNativeSeparators(
                                                   nodeDir + "/node_modules/npm/bin/npm-cli.js")});
        // The placeholder the package ships until its install script runs: still missing.
        write("node_modules/@opencode/cli/bin/opencode.exe",
              "echo \"Error: @opencode/cli's postinstall script was not run.\" >&2\n");
        QVERIFY(!CliInstaller::isProgram(program));
        QVERIFY(CliInstaller::repairPlan(native, host).ok());
        // The program in place: nothing to finish.
        write("node_modules/@opencode/cli/bin/opencode.exe", "MZ");
        const InstallPlan none = CliInstaller::repairPlan(native, host);
        QVERIFY(none.steps.isEmpty() && none.error.isEmpty());
    }

    // A step's own environment reaches the command.
    void stepEnvironment()
    {
        InstallPlan plan;
#ifdef Q_OS_WIN
        plan.steps.append({"env",
                           qEnvironmentVariable("COMSPEC", "cmd.exe"),
                           {"/d", "/c", "echo %SKYRIX_STEP%"},
                           {"SKYRIX_STEP=from-step"}});
#else
        plan.steps.append(
            {"env", "/bin/sh", {"-c", "echo $SKYRIX_STEP; exit 1"}, {"SKYRIX_STEP=from-step"}});
#endif
#ifdef Q_OS_WIN
        // cmd ends with 0: make the step fail so its output comes back.
        plan.steps[0].args = QStringList{"/d", "/c", "echo %SKYRIX_STEP% & exit 1"};
#endif
        CliInstaller installer;
        bool finished = false;
        QString message;
        installer.install(
            plan, [](const QString &) {},
            [&](bool, const QString &m) {
                finished = true;
                message = m;
            });
        QTRY_VERIFY_WITH_TIMEOUT(finished, 15000);
        QVERIFY2(message.contains("from-step"), qPrintable(message));
    }

    void nodeIsInstalledFirstWhenMissing()
    {
        const InstallPlan w = CliInstaller::plan(QStringLiteral("opencode"), windows(false));
        QVERIFY(w.ok());
        QCOMPARE(w.steps.size(), 2);
        QVERIFY(w.steps[0].program.endsWith(QStringLiteral("winget.exe")));
        QVERIFY(w.steps[0].args.contains(QStringLiteral("OpenJS.NodeJS.LTS")));
        QCOMPARE(w.steps[1].program, QStringLiteral("C:/Program Files/nodejs/node.exe"));
        QVERIFY(w.steps[1].args.contains(QStringLiteral("@opencode/cli")));
        // The shims need node: its folder goes on PATH too.
        QVERIFY(w.binDirs.contains(QStringLiteral("C:/Program Files/nodejs")));

        // No package manager for Node.js: says what to do instead.
        InstallHost bare = windows(false);
        bare.winget.clear();
        const InstallPlan none = CliInstaller::plan(QStringLiteral("codex"), bare);
        QVERIFY(!none.ok());
        QVERIFY(none.error.contains(QStringLiteral("nodejs.org")));
        QVERIFY(!CliInstaller::plan(QStringLiteral("codex"), linux(false)).ok());
        QVERIFY(!CliInstaller::plan(QStringLiteral("nope"), linux(true)).ok());
    }

    void tailKeepsReadableLines()
    {
        const QByteArray out =
            "Downloading...\r\n\x1b[32mstep one\x1b[0m\n"
            "  \xe2\x96\x88\xe2\x96\x88\xe2\x96\x91 60%\r \xe2\x96\x88\xe2\x96\x88 100%\n"
            "npm ERR! code EACCES\nnpm ERR! permission denied\n\n";
        QCOMPARE(CliInstaller::tail(out, 2),
                 QStringLiteral("npm ERR! code EACCES\nnpm ERR! permission denied"));
        QCOMPARE(CliInstaller::tail(out, 3).split('\n').first(), QStringLiteral("step one"));
    }

    void addToPathOnlyAddsExistingFolders()
    {
        QTemporaryDir dir;
        const QByteArray before = qgetenv("PATH");
        CliInstaller::addToPath({dir.path(), dir.path() + QStringLiteral("/missing")});
        const QString path = QString::fromLocal8Bit(qgetenv("PATH"));
        QVERIFY(path.contains(QDir::toNativeSeparators(dir.path())));
        QVERIFY(!path.contains(QStringLiteral("missing")));
        CliInstaller::addToPath({dir.path()}); // not twice
        QCOMPARE(QString::fromLocal8Bit(qgetenv("PATH")), path);
        qputenv("PATH", before);
    }

    void runsStepsInOrderAndStopsAtAFailure()
    {
        CliInstaller installer;
        InstallPlan ok;
        ok.steps = {say(QStringLiteral("one"), 0), say(QStringLiteral("two"), 0)};
        QStringList seen;
        bool finished = false, success = false;
        installer.install(
            ok, [&](const QString &label) { seen << label; },
            [&](bool good, const QString &) {
                finished = true;
                success = good;
            });
        QTRY_VERIFY_WITH_TIMEOUT(finished, 20000);
        QVERIFY(success);
        QCOMPARE(seen.size(), 2);

        InstallPlan bad;
        bad.steps = {say(QStringLiteral("broken here"), 3), say(QStringLiteral("never"), 0)};
        finished = false;
        QString message;
        seen.clear();
        installer.install(
            bad, [&](const QString &label) { seen << label; },
            [&](bool good, const QString &m) {
                finished = true;
                success = good;
                message = m;
            });
        QTRY_VERIFY_WITH_TIMEOUT(finished, 20000);
        QVERIFY(!success);
        QCOMPARE(seen.size(), 1);
        QCOMPARE(message, QStringLiteral("broken here"));

        // A plan that can't run answers at once with its reason.
        InstallPlan none;
        none.error = QStringLiteral("why");
        installer.install(
            none, [](const QString &) {},
            [&](bool good, const QString &m) {
                success = good;
                message = m;
            });
        QVERIFY(!success);
        QCOMPARE(message, QStringLiteral("why"));
    }
};

QTEST_GUILESS_MAIN(TestCliInstaller)
#include "test_cli_installer.moc"
