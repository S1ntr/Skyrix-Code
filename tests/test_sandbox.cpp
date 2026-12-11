#include "core/Sandbox.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace skyrix;

namespace {
void write(const QString &path, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text);
}
QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
} // namespace

class TestSandbox : public QObject {
    Q_OBJECT
    QString m_git;
    QString git(const QString &cwd, const QStringList &args)
    {
        QProcess p;
        p.setWorkingDirectory(cwd);
        p.start(m_git, QStringList{"-c", "user.name=t", "-c", "user.email=t@t"} + args);
        p.waitForFinished(30000);
        return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    }

private slots:
    void initTestCase()
    {
        m_git = QStandardPaths::findExecutable("git");
        if (m_git.isEmpty())
            QSKIP("git is not installed");
    }

    void slugs()
    {
        QCOMPARE(Sandbox::slug("Fix the login bug!"), QString("fix-the-login-bug"));
        QCOMPARE(Sandbox::slug("Přidej možnost zoomu"), QString("pridej-moznost-zoomu"));
        QCOMPARE(Sandbox::slug("???"), QString("session"));
    }

    void createApplyDiscard()
    {
        QTemporaryDir tmp;
        const QString proj = tmp.path() + "/app";
        write(proj + "/a.txt", "one\n");
        write(proj + "/gone.txt", "bye\n");
        git(proj, {"init", "-q"});
        git(proj, {"config", "core.autocrlf", "false"}); // same bytes on every machine
        git(proj, {"add", "."});
        git(proj, {"commit", "-q", "-m", "init"});
        // Work the user had not committed comes along.
        write(proj + "/a.txt", "one\nuncommitted\n");
        write(proj + "/notes.md", "draft\n");

        Sandbox sb(m_git);
        SandboxInfo info;
        QString error = "pending";
        sb.create(proj, tmp.path() + "/worktrees", "Fix the bug",
                  [&](const SandboxInfo &i, const QString &e) {
                      info = i;
                      error = e;
                  });
        QTRY_VERIFY_WITH_TIMEOUT(error != "pending", 30000);
        QCOMPARE(error, QString());
        QVERIFY(info.branch.startsWith("skyrix/fix-the-bug-"));
        QCOMPARE(read(info.worktree + "/a.txt"), QByteArray("one\nuncommitted\n"));
        QCOMPARE(read(info.worktree + "/notes.md"), QByteArray("draft\n"));

        // The agent works in the sandbox; the project is untouched.
        write(info.worktree + "/a.txt", "one\nuncommitted\nagent\n");
        write(info.worktree + "/src/new.cpp", "int x;\n");
        QVERIFY(QFile::remove(info.worktree + "/gone.txt"));
        QCOMPARE(read(proj + "/a.txt"), QByteArray("one\nuncommitted\n"));

        QStringList changed;
        bool got = false;
        sb.changes(info.worktree, info.base, [&](const QStringList &f) {
            changed = f;
            got = true;
        });
        QTRY_VERIFY(got);
        changed.sort();
        QCOMPARE(changed, QStringList({"a.txt", "gone.txt", "src/new.cpp"}));

        QStringList applied;
        QString newBase;
        error = "pending";
        sb.apply(proj, info, [&](const QStringList &f, const QString &b, const QString &e) {
            applied = f;
            newBase = b;
            error = e;
        });
        QTRY_VERIFY_WITH_TIMEOUT(error != "pending", 30000);
        QCOMPARE(error, QString());
        QCOMPARE(applied.size(), 3);
        QCOMPARE(read(proj + "/a.txt"), QByteArray("one\nuncommitted\nagent\n"));
        QCOMPARE(read(proj + "/src/new.cpp"), QByteArray("int x;\n"));
        QVERIFY(!QFile::exists(proj + "/gone.txt"));
        QCOMPARE(read(proj + "/notes.md"), QByteArray("draft\n")); // left as it was
        QVERIFY(newBase != info.base);

        // Later work applies only what is new.
        info.base = newBase;
        write(info.worktree + "/b.txt", "two\n");
        error = "pending";
        sb.apply(proj, info, [&](const QStringList &f, const QString &, const QString &e) {
            applied = f;
            error = e;
        });
        QTRY_VERIFY_WITH_TIMEOUT(error != "pending", 30000);
        QCOMPARE(error, QString());
        QCOMPARE(applied, QStringList({"b.txt"}));
        QCOMPARE(read(proj + "/b.txt"), QByteArray("two\n"));

        error = "pending";
        sb.discard(proj, info, [&](const QString &e) { error = e; });
        QTRY_VERIFY_WITH_TIMEOUT(error != "pending", 30000);
        QVERIFY(!QFile::exists(info.worktree));
        QVERIFY(git(proj, {"branch", "--list", info.branch}).isEmpty());
        QCOMPARE(read(proj + "/b.txt"), QByteArray("two\n")); // applied work stays
    }

    void needsARepository()
    {
        QTemporaryDir tmp;
        Sandbox sb(m_git);
        QString error = "pending";
        sb.create(tmp.path(), tmp.path() + "/wt", "x",
                  [&](const SandboxInfo &, const QString &e) { error = e; });
        QTRY_VERIFY(error != "pending");
        QVERIFY(!error.isEmpty());
    }
};

QTEST_MAIN(TestSandbox)
#include "test_sandbox.moc"
