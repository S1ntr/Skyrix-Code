#include <QTemporaryDir>
#include <QtTest>

#include "core/ProjectMemory.h"

using namespace skyrix;

class TestProjectMemory : public QObject {
    Q_OBJECT

    static void write(const QString &path, const QByteArray &data)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }

private slots:
    void readsTheKnownFilesInOrder()
    {
        QTemporaryDir dir;
        QVERIFY(loadProjectMemory(dir.path()).isEmpty());
        QVERIFY(projectMemoryPrompt({}).isEmpty());

        write(dir.filePath("CLAUDE.md"), "Use tabs.\n");
        write(dir.filePath("AGENTS.md"), "  Run ctest before committing.  \n");
        write(dir.filePath("README.md"), "not memory");
        const QList<MemoryFile> files = loadProjectMemory(dir.path());
        QCOMPARE(files.size(), 2);
        QCOMPARE(files[0].name, QString("AGENTS.md"));
        QCOMPARE(files[0].content, QString("Run ctest before committing."));
        QCOMPARE(files[1].name, QString("CLAUDE.md"));

        const QString prompt = projectMemoryPrompt(files);
        QVERIFY(prompt.contains("<project-file name=\"AGENTS.md\">"));
        QVERIFY(prompt.indexOf("AGENTS.md") < prompt.indexOf("CLAUDE.md"));
        QVERIFY(!prompt.contains("not memory"));
    }

    void skipsCopiesAndCutsLongFiles()
    {
        QTemporaryDir dir;
        write(dir.filePath("AGENTS.md"), "Same rules.");
        write(dir.filePath("CLAUDE.md"), "Same rules.\n");
        QCOMPARE(loadProjectMemory(dir.path()).size(), 1);

        write(dir.filePath("SKYRIX.md"), QByteArray(100, 'a') + "\xc4\x8d" + QByteArray(100, 'b'));
        const QList<MemoryFile> cut = loadProjectMemory(dir.path(), {101, 1000});
        QCOMPARE(cut[0].name, QString("SKYRIX.md"));
        QVERIFY(cut[0].cut);
        QCOMPARE(cut[0].content, QString(100, 'a')); // not half of "č"
        QVERIFY(projectMemoryPrompt(cut).contains("cut at the size limit"));

        // The total budget stops further files.
        QCOMPARE(loadProjectMemory(dir.path(), {1000, 150}).size(), 1);
    }
};

QTEST_GUILESS_MAIN(TestProjectMemory)
#include "test_projectmemory.moc"
