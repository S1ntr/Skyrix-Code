#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "app/ProjectDiffModel.h"
#include "core/GitDiff.h"

using namespace skyrix;

class TestGitDiff : public QObject {
    Q_OBJECT

    static bool git(const QString &dir, const QStringList &args)
    {
        QProcess p;
        p.setWorkingDirectory(dir);
        p.start(QStringLiteral("git"), args);
        return p.waitForFinished(30000) && p.exitCode() == 0;
    }
    static void write(const QString &path, const QByteArray &data)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    static QStringList kinds(const ProjectDiffModel &m)
    {
        QStringList out;
        for (int i = 0; i < m.rowCount(); ++i)
            out << m.data(m.index(i), ProjectDiffModel::KindRole).toString();
        return out;
    }

private slots:
    void parsesHunksAndNumbers()
    {
        const QByteArray diff = "diff --git a/src/a.cpp b/src/a.cpp\n"
                                "index 1..2 100644\n"
                                "--- a/src/a.cpp\n"
                                "+++ b/src/a.cpp\n"
                                "@@ -10,4 +10,5 @@ int main()\n"
                                " one\n"
                                "-two\n"
                                "+TWO\n"
                                "+three\n"
                                " four\n"
                                "--- not a header\n"
                                "\\ No newline at end of file\n";
        const QList<GitDiffFile> files = parseGitDiff(diff);
        QCOMPARE(files.size(), 1);
        const GitDiffFile &f = files.first();
        QCOMPARE(f.path, QStringLiteral("src/a.cpp"));
        QCOMPARE(f.status, QStringLiteral("M"));
        QCOMPARE(f.added, 2);
        QCOMPARE(f.removed, 2); // "-two" and the "--- not a header" line inside the hunk
        QCOMPARE(f.hunks.size(), 1);
        const GitDiffHunk &h = f.hunks.first();
        QCOMPARE(h.section, QStringLiteral("int main()"));
        QCOMPARE(h.lines.size(), 6);
        QCOMPARE(h.lines.at(0).oldNo, 10);
        QCOMPARE(h.lines.at(0).newNo, 10);
        QCOMPARE(h.lines.at(1).sign, '-');
        QCOMPARE(h.lines.at(1).oldNo, 11);
        QCOMPARE(h.lines.at(1).newNo, 0);
        QCOMPARE(h.lines.at(2).newNo, 11);
        QCOMPARE(h.lines.at(3).newNo, 12);
        QCOMPARE(h.lines.at(4).oldNo, 12);
        QCOMPARE(h.lines.at(4).newNo, 13);
        QCOMPARE(h.lines.at(5).text, QStringLiteral("-- not a header"));
    }

    void newDeletedRenamedBinary()
    {
        const QByteArray diff = "diff --git a/n.txt b/n.txt\n"
                                "new file mode 100644\n"
                                "--- /dev/null\n"
                                "+++ b/n.txt\n"
                                "@@ -0,0 +1,2 @@\n"
                                "+a\n"
                                "+b\n"
                                "diff --git a/d.txt b/d.txt\n"
                                "deleted file mode 100644\n"
                                "--- a/d.txt\n"
                                "+++ /dev/null\n"
                                "@@ -1 +0,0 @@\n"
                                "-gone\n"
                                "diff --git a/old name.txt b/new name.txt\n"
                                "similarity index 90%\n"
                                "rename from old name.txt\n"
                                "rename to new name.txt\n"
                                "diff --git a/img.png b/img.png\n"
                                "Binary files a/img.png and b/img.png differ\n"
                                "diff --git \"a/sp\\303\\251cial.txt\" \"b/sp\\303\\251cial.txt\"\n"
                                "--- \"a/sp\\303\\251cial.txt\"\n"
                                "+++ \"b/sp\\303\\251cial.txt\"\n"
                                "@@ -1 +1 @@\n"
                                "-x\n"
                                "+y\n";
        const QList<GitDiffFile> files = parseGitDiff(diff);
        QCOMPARE(files.size(), 5);
        QCOMPARE(files.at(0).status, QStringLiteral("A"));
        QCOMPARE(files.at(0).hunks.first().lines.at(0).newNo, 1);
        QCOMPARE(files.at(1).status, QStringLiteral("D"));
        QCOMPARE(files.at(1).path, QStringLiteral("d.txt"));
        QCOMPARE(files.at(1).hunks.first().lines.at(0).oldNo, 1);
        QCOMPARE(files.at(2).status, QStringLiteral("R"));
        QCOMPARE(files.at(2).path, QStringLiteral("new name.txt"));
        QCOMPARE(files.at(2).oldPath, QStringLiteral("old name.txt"));
        QVERIFY(files.at(3).binary);
        QCOMPARE(files.at(3).path, QStringLiteral("img.png"));
        QCOMPARE(files.at(4).path, QString::fromUtf8("spécial.txt"));
    }

    void untrackedFile()
    {
        const GitDiffFile f =
            untrackedFileDiff(QStringLiteral("x.txt"), QStringLiteral("a\r\nb\n"), false);
        QCOMPARE(f.status, QStringLiteral("?"));
        QCOMPARE(f.added, 2);
        QCOMPARE(f.hunks.first().lines.at(1).text, QStringLiteral("b"));
        QCOMPARE(f.hunks.first().lines.at(1).newNo, 2);
    }

    // A real repository: the model reads git off the UI thread, lists modified, deleted and
    // new files, collapses a file and gives one more context.
    void modelOnRealRepo()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        if (!git(root, {"init", "-q"}))
            QSKIP("git is not available");
        git(root, {"config", "user.email", "t@example.com"});
        git(root, {"config", "user.name", "t"});
        QByteArray body;
        for (int i = 1; i <= 60; ++i)
            body += "line " + QByteArray::number(i) + "\n";
        write(root + "/a.txt", body);
        write(root + "/gone.txt", "bye\n");
        QVERIFY(git(root, {"add", "."}));
        QVERIFY(git(root, {"commit", "-q", "-m", "init"}));
        QByteArray changed = body;
        changed.replace("line 5\n", "line five\n");
        changed.replace("line 50\n", "line fifty\n");
        write(root + "/a.txt", changed);
        QFile::remove(root + "/gone.txt");
        write(root + "/new.txt", "hello\nworld\n");

        ProjectDiffModel m;
        QSignalSpy loading(&m, &ProjectDiffModel::loadingChanged);
        m.load(root);
        QVERIFY(m.loading());
        QTRY_VERIFY_WITH_TIMEOUT(!m.loading(), 30000);
        QCOMPARE(m.fileCount(), 3);
        QCOMPARE(m.added(), 4); // two edits + two new lines
        QCOMPARE(m.removed(), 3);
        const QStringList k = kinds(m);
        QCOMPARE(k.count(QStringLiteral("file")), 3);
        // a.txt: unchanged lines before the first hunk and between the two hunks.
        QCOMPARE(k.at(1), QStringLiteral("gap"));
        QCOMPARE(m.data(m.index(1), ProjectDiffModel::CountRole).toInt(), 1);
        QVERIFY(k.count(QStringLiteral("gap")) >= 2);
        QCOMPARE(m.headerRow(3), 0);
        QVERIFY(m.nextHeaderRow(0) > 0);

        m.toggle(QStringLiteral("a.txt"));
        QCOMPARE(kinds(m).first(), QStringLiteral("file"));
        QCOMPARE(kinds(m).at(1), QStringLiteral("file")); // collapsed: no rows of its own
        m.toggle(QStringLiteral("a.txt"));

        const int before = m.rowCount();
        m.expandContext(QStringLiteral("a.txt"));
        QTRY_VERIFY_WITH_TIMEOUT(!m.loading(), 30000);
        QVERIFY(m.rowCount() > before);
    }
};

QTEST_GUILESS_MAIN(TestGitDiff)
#include "test_gitdiff.moc"
