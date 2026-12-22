#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "app/FileTreeModel.h"
#include "core/FileIndex.h"
#include "core/FileOps.h"
#include "platform/DirWatcher.h"

using namespace skyrix;

class TestFiles : public QObject {
    Q_OBJECT

    static void write(const QString &path, const QByteArray &text)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
    }
    template <size_t N> static QByteArray raw(const char (&s)[N]) { return QByteArray(s, N - 1); }
    static bool git(const QString &dir, const QStringList &args)
    {
        QProcess p;
        p.setWorkingDirectory(dir);
        p.start(QStandardPaths::findExecutable("git"), args);
        return p.waitForFinished(15000) && p.exitCode() == 0;
    }
    static FileScan scanOf(GitFileIndex &index, const QString &root)
    {
        FileScan out;
        bool done = false;
        index.scan(root, [&](const FileScan &s) {
            out = s;
            done = true;
        });
        QTest::qWaitFor([&] { return done; }, 15000);
        return out;
    }

private slots:
    void parsers()
    {
        QCOMPARE(GitFileIndex::parseLsFiles(raw("b.txt\0src/a.cpp\0b.txt\0")),
                 QStringList({"b.txt", "src/a.cpp"}));
        const QByteArray status =
            raw(" M src/a.cpp\0?? new/\0R  to.txt\0from.txt\0A  added.h\0UU c.txt\0");
        const auto s = GitFileIndex::parseStatus(status);
        QCOMPARE(s.value("src/a.cpp"), QString("M"));
        QCOMPARE(s.value("new"), QString("U"));
        QCOMPARE(s.value("to.txt"), QString("R"));
        QVERIFY(!s.contains("from.txt"));
        QCOMPARE(s.value("added.h"), QString("A"));
        QCOMPARE(s.value("c.txt"), QString("C"));
    }

    void walkSkipsHeavyFolders()
    {
        QTemporaryDir dir;
        write(dir.filePath("src/main.cpp"), "x");
        write(dir.filePath("node_modules/pkg/index.js"), "x");
        write(dir.filePath("README.md"), "x");
        const FileScan s = GitFileIndex::walk(dir.path(), 100);
        QCOMPARE(s.files, QStringList({"README.md", "src/main.cpp"}));
        QVERIFY(!s.git);
        QCOMPARE(GitFileIndex::walk(dir.path(), 1).truncated, true);
        // An empty folder has no file to bring it in: listed on its own.
        QVERIFY(QDir().mkpath(dir.filePath("empty/inner")));
        QCOMPARE(GitFileIndex::walk(dir.path(), 100).dirs, QStringList({"empty", "empty/inner"}));
    }

    void gitRepositoryRespectsIgnoreAndStatus()
    {
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("git is not installed");
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(git(root, {"init", "-q"}));
        write(root + "/.gitignore", "build/\n");
        write(root + "/src/a.cpp", "int a;\n");
        write(root + "/build/out.obj", "x");
        QVERIFY(git(root, {"add", "."}));
        QVERIFY(
            git(root, {"-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", "init"}));
        write(root + "/src/a.cpp", "int a = 1;\n");
        write(root + "/notes.txt", "new\n");

        GitFileIndex index;
        const FileScan s = scanOf(index, root);
        QVERIFY(s.git);
        QCOMPARE(s.files, QStringList({".gitignore", "notes.txt", "src/a.cpp"}));
        QCOMPARE(s.status.value("src/a.cpp"), QString("M"));
        QCOMPARE(s.status.value("notes.txt"), QString("U"));
        QVERIFY(s.dirs.isEmpty());
        QVERIFY(QDir().mkpath(root + "/drafts"));
        QCOMPARE(scanOf(index, root).dirs, QStringList({"drafts"})); // empty: git lists no file

        // Not a repository: walked directly.
        QTemporaryDir plain;
        write(plain.filePath("x.txt"), "x");
        const FileScan p = scanOf(index, plain.path());
        QVERIFY(!p.git);
        QCOMPARE(p.files, QStringList({"x.txt"}));
    }

    void watcherSeesChangesDeepInTheTree()
    {
        QVERIFY(DirWatcher::relevant("src/a.cpp"));
        QVERIFY(DirWatcher::relevant(".git/index"));
        QVERIFY(!DirWatcher::relevant(".git/objects/ab/cdef"));
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("a/b/c"));
        DirWatcher w;
        QSignalSpy changed(&w, &DirWatcher::changed);
        w.setRoot(dir.path());
        QTest::qWait(200);
        write(dir.filePath("a/b/c/new.txt"), "x");
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(), 5000);
        QStringList all;
        for (const auto &args : changed)
            all << args.at(0).toStringList();
        QVERIFY2(all.join(',').contains("new.txt") || all.contains("*") || all.contains("a/b/c"),
                 qPrintable(all.join(',')));
    }

    // Leaving a folder nothing changes in must not wait for a change there: the window hung.
    void watcherStopsAtOnce()
    {
        QTemporaryDir a;
        QTemporaryDir b;
        DirWatcher w;
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 400; ++i) {
            w.setRoot(i % 2 ? a.path() : b.path());
            if (i % 3 == 0)
                write(a.filePath("x.txt"), QByteArray::number(i));
        }
        w.setRoot({});
        QVERIFY2(t.elapsed() < 10000, qPrintable(QString::number(t.elapsed())));
    }

    // A folder without git is walked aside: asking for it returns at once.
    void walkingDoesNotHoldTheCaller()
    {
        QTemporaryDir dir;
        for (int i = 0; i < 50; ++i)
            write(dir.filePath(QStringLiteral("d%1/f.txt").arg(i)), "x");
        GitFileIndex index;
        index.setGitExecutable({});
        bool done = false;
        FileScan out;
        index.scan(dir.path(), [&](const FileScan &s) {
            QCOMPARE(QThread::currentThread(), qApp->thread());
            out = s;
            done = true;
        });
        QVERIFY(!done);
        QTRY_VERIFY(done);
        QCOMPARE(out.files.size(), 50);
        QVERIFY(!out.truncated);
        // Deeper than Windows' old limit of 260 characters.
        const QString deep = QStringList(6, QString(60, QLatin1Char('n'))).join(QLatin1Char('/'));
        write(dir.filePath(deep + "/ž.txt"), "x");
        QVERIFY(GitFileIndex::walk(dir.path(), 100).files.contains(deep + "/ž.txt"));
        std::atomic_bool stop{true};
        QVERIFY(GitFileIndex::walk(dir.path(), 100, &stop).truncated);
    }

    void fileOperations()
    {
        QTemporaryDir dir;
        const QString root = dir.filePath("proj");
        QDir().mkpath(root + "/src");
        write(root + "/src/a.txt", "a");
        FileOps ops(root);

        QVERIFY(!ops.createFile("src", "../escape.txt").ok());
        QVERIFY(!ops.createFile("src", "bad:name").ok());
        QCOMPARE(ops.createFile("src", "b.txt").paths, QStringList({"src/b.txt"}));
        QVERIFY(!ops.createFile("src", "b.txt").ok()); // exists
        QCOMPARE(ops.createFolder("", "docs").paths, QStringList({"docs"}));

        QCOMPARE(ops.rename("src/b.txt", "c.txt").paths, QStringList({"src/c.txt"}));
        QVERIFY(QFile::exists(root + "/src/c.txt"));

        QCOMPARE(ops.duplicate("src/a.txt").paths, QStringList({"src/a copy.txt"}));
        QCOMPARE(ops.duplicate("src/a.txt").paths, QStringList({"src/a copy 2.txt"}));

        QCOMPARE(ops.copy({"src/a.txt"}, "docs").paths, QStringList({"docs/a.txt"}));
        QCOMPARE(ops.move({"src/c.txt"}, "docs").paths, QStringList({"docs/c.txt"}));
        QVERIFY(!QFile::exists(root + "/src/c.txt"));
        QVERIFY(!ops.move({"docs/c.txt"}, "..").ok()); // outside the project
        QVERIFY(!ops.copy({"docs"}, "docs").ok());     // into itself

        // From outside the project: copied in, the original stays.
        write(dir.filePath("outside/x.md"), "x");
        QCOMPARE(ops.import({dir.filePath("outside/x.md")}, "docs").paths,
                 QStringList({"docs/x.md"}));
        QVERIFY(QFile::exists(dir.filePath("outside/x.md")));
        QVERIFY(!ops.import({dir.filePath("outside/x.md")}, "../outside").ok());

        QVERIFY(ops.remove({"docs/x.md", "src/a copy.txt"}).ok());
        QVERIFY(!QFile::exists(root + "/docs/x.md"));
        QVERIFY(!ops.remove({".."}).ok());
        QVERIFY(QFile::exists(dir.filePath("outside/x.md")));
    }

    void undoTakesOperationsBack()
    {
        QTemporaryDir dir;
        const QString root = dir.filePath("proj");
        write(root + "/src/a.txt", "a");
        QDir().mkpath(root + "/docs");
        FileOps ops(root);

        const auto renamed = ops.rename("src/a.txt", "b.txt");
        QVERIFY(ops.undo(renamed.changes).ok());
        QVERIFY(QFile::exists(root + "/src/a.txt") && !QFile::exists(root + "/src/b.txt"));

        const auto moved = ops.move({"src/a.txt"}, "docs");
        QVERIFY(QFile::exists(root + "/docs/a.txt"));
        QCOMPARE(ops.undo(moved.changes).paths, QStringList({"src/a.txt"}));
        QVERIFY(QFile::exists(root + "/src/a.txt"));

        const auto made = ops.createFile("docs", "n.txt");
        QVERIFY(ops.undo(made.changes).ok());
        QVERIFY(!QFile::exists(root + "/docs/n.txt"));

        const auto copied = ops.duplicate("src/a.txt");
        QVERIFY(QFile::exists(root + "/src/a copy.txt"));
        QVERIFY(ops.undo(copied.changes).ok());
        QVERIFY(!QFile::exists(root + "/src/a copy.txt"));

        // Undo refuses to overwrite something that took the place meanwhile.
        const auto again = ops.rename("src/a.txt", "c.txt");
        write(root + "/src/a.txt", "new");
        QVERIFY(!ops.undo(again.changes).ok());
        QCOMPARE(QFile(root + "/src/a.txt").size(), qint64(3));

        // Deleted items return from the trash where the system tells us where they lie.
        const auto removed = ops.remove({"src/c.txt"});
        QVERIFY(removed.ok() && !QFile::exists(root + "/src/c.txt"));
        if (!removed.changes.isEmpty()) {
            QVERIFY(ops.undo(removed.changes).ok());
            QVERIFY(QFile::exists(root + "/src/c.txt"));
        }
    }

    void treeFollowsAFolderThatKeepsChanging()
    {
        // Live: a change rescans at once; changes that keep coming (a build, a database being
        // written) never hold the tree back, and a slow scan is never thrown away.
        struct SlowIndex : IFileIndex {
            int started = 0;
            void scan(const QString &root, std::function<void(const FileScan &)> done) override
            {
                const int n = ++started;
                QTimer::singleShot(150, [done, root, n] {
                    FileScan s;
                    s.root = root;
                    for (int i = 0; i < n; ++i)
                        s.files << QStringLiteral("f%1.txt").arg(i);
                    done(s);
                });
            }
        } index;
        QTemporaryDir dir; // quiet: only the changes below count
        FileTreeModel m(&index);
        m.setRoot(dir.path());
        QTRY_COMPARE(m.rowCount(), 1); // the first scan
        const int before = index.started;
        m.refreshSoon(); // a change: scanning again right away
        QCOMPARE(index.started, before + 1);
        // Changes every 20 ms for a second: the tree still updates several times meanwhile.
        int seenRows = m.rowCount();
        int updates = 0;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 1000) {
            m.refreshSoon();
            QTest::qWait(20);
            if (m.rowCount() != seenRows) {
                seenRows = m.rowCount();
                ++updates;
            }
        }
        QVERIFY2(updates >= 3, qPrintable(QString::number(updates)));
        // The last change is in once the folder is quiet.
        QTRY_COMPARE(m.rowCount(), index.started);
    }

    void scansBackOffAndPause()
    {
        // Each scan runs git: changes that never stop must not mean scans that never stop.
        struct QuickIndex : IFileIndex {
            int started = 0;
            void scan(const QString &root, std::function<void(const FileScan &)> done) override
            {
                ++started;
                FileScan s;
                s.root = root;
                done(s);
            }
        } index;
        QTemporaryDir dir;
        FileTreeModel m(&index);
        m.setRoot(dir.path());
        const int before = index.started;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 2500) {
            m.refreshSoon();
            QTest::qWait(10);
        }
        QVERIFY2(index.started - before <= 6, qPrintable(QString::number(index.started - before)));
        m.setPaused(true);
        const int paused = index.started;
        m.refreshSoon();
        QTest::qWait(50);
        QCOMPARE(index.started, paused);
        m.setPaused(false); // catches up
        QTRY_VERIFY(index.started > paused);
    }

    void modelBuildsSortedTreeWithStatus()
    {
        FileTreeModel m(nullptr);
        FileScan s;
        s.root = "/p";
        s.git = true;
        s.files = {"b.txt", "src/z.cpp", "src/A.h", "docs/readme.md", "a.txt"};
        s.status = {{"src/z.cpp", "M"}};
        m.apply(s);
        QCOMPARE(m.rowCount(), 4);
        // Folders first, then files, case-insensitive.
        QStringList top;
        for (int r = 0; r < m.rowCount(); ++r)
            top << m.data(m.index(r, 0), Qt::DisplayRole).toString();
        QCOMPARE(top, QStringList({"docs", "src", "a.txt", "b.txt"}));
        const QModelIndex src = m.index(1, 0);
        QVERIFY(m.hasChildren(src));
        QCOMPARE(m.data(src, FileTreeModel::StatusRole).toString(), QString("*"));
        QCOMPARE(m.data(m.index(0, 0, src), Qt::DisplayRole).toString(), QString("A.h"));
        const QModelIndex z = m.indexOfPath("src/z.cpp");
        QVERIFY(z.isValid());
        QCOMPARE(m.parent(z), src);
        QCOMPARE(m.data(z, FileTreeModel::StatusRole).toString(), QString("M"));
        QCOMPARE(m.data(z, FileTreeModel::IconRole).toString(), QString("file-code"));
        QCOMPARE(FileTreeModel::iconFor("logo.PNG"), QString("file-image"));
        QCOMPARE(FileTreeModel::iconFor("README.md"), QString("file-text"));
        QCOMPARE(FileTreeModel::iconFor("CMakeLists.txt"), QString("file-code"));
        QCOMPARE(FileTreeModel::iconFor("archive.bin"), QString("file"));
        QCOMPARE(m.data(src, FileTreeModel::IconRole).toString(), QString("folder"));
        QCOMPARE(m.pathOf(z), QString("src/z.cpp"));
        QCOMPARE(m.changedCount(), 1);

        // Searching inside files: case-insensitive, line numbers, indentation dropped.
        {
            QTemporaryDir d;
            QFile f(d.filePath("x.cpp"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("int a;\r\n    // Hello World\r\nhello again\n");
            f.close();
            QFile bin(d.filePath("b.bin"));
            QVERIFY(bin.open(QIODevice::WriteOnly));
            bin.write(QByteArray("hello\0world", 11));
            bin.close();
            const QVariantList hits =
                FileTreeModel::findIn(d.path(), {"x.cpp", "b.bin", "missing.txt"}, "HELLO", 10);
            QCOMPARE(hits.size(), 2);
            const QVariantMap h = hits[0].toMap();
            QCOMPARE(h["line"].toInt(), 2);
            QCOMPARE(h["text"].toString(), QString("// Hello World"));
            QCOMPARE(h["start"].toInt(), 3);
            QCOMPARE(h["length"].toInt(), 5);
            QCOMPARE(h["iconName"].toString(), QString("file-code"));
            QCOMPARE(FileTreeModel::findIn(d.path(), {"x.cpp"}, "hello", 1).size(), 1);
            QVERIFY(FileTreeModel::findIn(d.path(), {"x.cpp"}, "", 10).isEmpty());
        }

        // The same scan again does not reset the view.
        QSignalSpy reset(&m, &QAbstractItemModel::modelReset);
        m.apply(s);
        QCOMPARE(reset.size(), 0);
    }
};

QTEST_MAIN(TestFiles)
#include "test_files.moc"
