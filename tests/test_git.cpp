#include <QJsonArray>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "core/GitInfo.h"
#include "tools/GitTools.h"

using namespace skyrix;

class TestGit : public QObject {
    Q_OBJECT

    static ToolResult run(ITool &tool, const QJsonObject &input, const QString &root)
    {
        ToolJob *job = tool.start(input, {root, QStringLiteral("s")}, nullptr);
        QSignalSpy done(job, &ToolJob::finished);
        if (!done.wait(30000))
            return {QStringLiteral("timeout"), true, {}};
        const ToolResult r = done.first().first().value<ToolResult>();
        delete job;
        return r;
    }
    static void git(const QString &dir, const QStringList &args)
    {
        QProcess p;
        p.setWorkingDirectory(dir);
        p.start(QStringLiteral("git"), args);
        QVERIFY(p.waitForFinished(30000));
        QVERIFY2(p.exitCode() == 0, p.readAllStandardError().constData());
    }
    static void write(const QString &path, const QByteArray &data)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }

    // Entries as git prints them with -z: each ends with a NUL byte.
    static QByteArray nul(const QList<QByteArray> &entries)
    {
        QByteArray out;
        for (const QByteArray &e : entries) {
            out += e;
            out += char(0);
        }
        return out;
    }

private slots:
    void initTestCase() { qRegisterMetaType<ToolResult>(); }

    void parsesPorcelain()
    {
        const QByteArray z =
            nul({"## main...origin/main [ahead 2, behind 1]", " M src/a.cpp", "A  src/new.h",
                 "R  src/b2.cpp", "src/b.cpp", "?? notes.txt", "UU conflict.txt"});
        GitSummary s = parseGitStatus(z);
        QVERIFY(s.isRepo);
        QCOMPARE(s.branch, QStringLiteral("main"));
        QCOMPARE(s.upstream, QStringLiteral("origin/main"));
        QCOMPARE(s.ahead, 2);
        QCOMPARE(s.behind, 1);
        QCOMPARE(s.files.size(), 5);
        QCOMPARE(s.files[0].status, QStringLiteral("M"));
        QVERIFY(!s.files[0].staged);
        QCOMPARE(s.files[1].status, QStringLiteral("A"));
        QVERIFY(s.files[1].staged);
        QCOMPARE(s.files[2].path, QStringLiteral("src/b2.cpp"));
        QCOMPARE(s.files[3].status, QStringLiteral("?"));
        QCOMPARE(s.files[4].status, QStringLiteral("U"));

        applyNumstat(s, nul({"3\t1\tsrc/a.cpp", "10\t0\tsrc/new.h", "-\t-\tlogo.png"}));
        QCOMPARE(s.files[0].added, 3);
        QCOMPARE(s.files[0].removed, 1);
        QCOMPARE(s.added, 13);
        QCOMPARE(s.removed, 1);
        QVERIFY(describeGitSummary(s).contains("M src/a.cpp  +3 -1"));
    }

    void newRepoAndDetachedHead()
    {
        QCOMPARE(parseGitStatus(QByteArray("## No commits yet on main\0", 26)).branch,
                 QStringLiteral("main"));
        QVERIFY(parseGitStatus(QByteArray("## HEAD (no branch)\0", 20)).branch.isEmpty());
        QVERIFY(!parseGitStatus({}).isRepo);
    }

    void diffArgumentsRefuseOptions()
    {
        const QStringList a = GitDiffTool::arguments({{"ref", "--output=x"}, {"path", "src"}});
        QVERIFY(!a.contains("--output=x"));
        QCOMPARE(a.last(), QStringLiteral("src"));
        QString error;
        QVERIFY(GitBranchTool::steps({{"action", "create"}, {"name", "-D"}}, &error).isEmpty());
        QVERIFY(GitCommitTool::steps({{"message", "  "}}, &error).isEmpty());
        QCOMPARE(diffStat("--- a/x\n+++ b/x\n@@\n-old\n+new\n+more\n"), QString("+2 −1"));
    }

    void toolsWorkOnARealRepo()
    {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("git is not installed");
        QTemporaryDir dir;
        const QString root = dir.path();
        git(root, {"init", "-q", "-b", "main"});
        git(root, {"config", "user.email", "test@example.com"});
        git(root, {"config", "user.name", "Test"});
        write(root + "/a.txt", "one\ntwo\n");
        git(root, {"add", "-A"});
        git(root, {"commit", "-q", "-m", "first"});
        write(root + "/a.txt", "one\nTWO\nthree\n");
        write(root + "/b.txt", "new\n");

        GitStatusTool status;
        ToolResult r = run(status, {}, root);
        QVERIFY2(!r.isError, qPrintable(r.content));
        QVERIFY(r.content.contains("Branch: main"));
        QVERIFY2(r.content.contains("M a.txt  +2 -1"), qPrintable(r.content));
        QVERIFY(r.content.contains("? b.txt"));

        GitDiffTool diff;
        r = run(diff, {{"path", "a.txt"}}, root);
        QVERIFY(r.content.contains("+TWO"));
        QCOMPARE(r.meta, QString("+2 −1"));

        GitCommitTool commit;
        r = run(commit, {{"message", "second"}, {"all", true}}, root);
        QVERIFY2(!r.isError, qPrintable(r.content));
        QVERIFY(!r.meta.isEmpty()); // the short hash

        GitLogTool log;
        r = run(log, {{"count", 5}}, root);
        QVERIFY(r.content.contains("second"));
        QCOMPARE(r.meta, QStringLiteral("2 commits"));

        GitBranchTool branch;
        r = run(branch, {{"action", "create"}, {"name", "feature"}}, root);
        QVERIFY2(!r.isError, qPrintable(r.content));
        r = run(status, {}, root);
        QVERIFY(r.content.contains("Branch: feature"));
        QVERIFY(r.content.contains("Working tree clean"));

        // A failing step reports git's own error.
        r = run(branch, {{"action", "switch"}, {"name", "nope"}}, root);
        QVERIFY(r.isError);
    }
};

QTEST_GUILESS_MAIN(TestGit)
#include "test_git.moc"
