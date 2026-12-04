#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "app/EditorController.h"
#include "core/DocumentHighlighter.h"

#include <QTextBlock>
#include <QTextDocument>

using namespace skyrix;

class TestEditor : public QObject {
    Q_OBJECT

    static void write(const QString &path, const QByteArray &text)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
    }
    static QByteArray read(const QString &path)
    {
        QFile f(path);
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    }

private slots:
    void openEditSave()
    {
        QTemporaryDir dir;
        write(dir.filePath("docs/readme.md"), "# Title\n");
        write(dir.filePath("src/a.cpp"), "int a;\n");
        EditorController e;
        e.setRoot(dir.path());
        QCOMPARE(e.open("docs/readme.md"), 0);
        QVERIFY(e.markdown());
        QCOMPARE(e.text(), QString("# Title\n"));
        QCOMPARE(e.open("src/a.cpp"), 1);
        QCOMPARE(e.language(), QString("cpp"));
        QCOMPARE(e.open("docs/readme.md"), 0); // focuses the open tab
        QCOMPARE(e.documents().size(), 2);

        e.edit("# Title\n\nMore\n");
        QVERIFY(e.dirty());
        QVERIFY(e.anyDirty());
        QVERIFY(e.documents()[0].toMap()["dirty"].toBool());
        QVERIFY(e.save());
        QVERIFY(!e.dirty());
        QCOMPARE(read(dir.filePath("docs/readme.md")), QByteArray("# Title\n\nMore\n"));

        e.close(0);
        QCOMPARE(e.documents().size(), 1);
        QCOMPARE(e.path(), QString("src/a.cpp"));
    }

    void staysInsideTheProject()
    {
        QTemporaryDir dir;
        QTemporaryDir other;
        write(other.filePath("secret.txt"), "x");
        EditorController e;
        e.setRoot(dir.filePath("proj"));
        QDir().mkpath(dir.filePath("proj"));
        QCOMPARE(e.open("../" + QFileInfo(other.path()).fileName() + "/secret.txt"), -1);
        QCOMPARE(e.open(other.filePath("secret.txt")), -1);
        QVERIFY(e.documents().isEmpty());
    }

    void binaryAndMissingAreReadOnly()
    {
        QTemporaryDir dir;
        write(dir.filePath("img.bin"), QByteArray("PNG\0\0data", 9));
        EditorController e;
        e.setRoot(dir.path());
        e.open("img.bin");
        QVERIFY(e.readOnly());
        QVERIFY(!e.problem().isEmpty());
        e.edit("changed");
        QVERIFY(!e.dirty());
        QVERIFY(!e.save());
    }

    void followsDiskOrFlagsConflict()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("a.txt");
        write(file, "one\n");
        EditorController e;
        e.setRoot(dir.path());
        e.open("a.txt");
        QSignalSpy reloaded(&e, &EditorController::textReloaded);
        QTest::qWait(1100); // a different modification time
        write(file, "two\n");
        QTRY_COMPARE(e.text(), QString("two\n")); // unchanged here: follows the disk
        QVERIFY(reloaded.size() >= 1);
        e.edit("mine\n");
        QTest::qWait(1100);
        write(file, "three\n");
        QTRY_VERIFY(e.changedOnDisk()); // unsaved text is kept, the user decides
        QCOMPARE(e.text(), QString("mine\n"));
        e.reload();
        QCOMPARE(e.text(), QString("three\n"));
        QVERIFY(!e.changedOnDisk());
    }

    void highlightsWholeDocument()
    {
        QTextDocument doc;
        doc.setPlainText("int a = 1; /* start\nstill comment */\nreturn a;\n");
        DocumentHighlighter h(&doc);
        h.setColors({{"keyword", QColor("#ff0000")},
                     {"comment", QColor("#00ff00")},
                     {"type", QColor("#ff00ff")},
                     {"number", QColor("#0000ff")}});
        h.setLanguage("cpp");
        auto colorAt = [&](int block, int pos) {
            const QTextBlock b = doc.findBlockByNumber(block);
            for (const QTextLayout::FormatRange &r : b.layout()->formats())
                if (pos >= r.start && pos < r.start + r.length)
                    return r.format.foreground().color().name();
            return QString();
        };
        QCOMPARE(colorAt(0, 0), QString("#ff00ff")); // int (type)
        QCOMPARE(colorAt(0, 8), QString("#0000ff")); // 1
        QCOMPARE(colorAt(1, 2), QString("#00ff00")); // comment spans two lines
        QCOMPARE(colorAt(2, 0), QString("#ff0000")); // return
        // Markdown: headings and code, never capitalised words.
        const QList<SyntaxToken> md = tokenize("# Title\nNative `code` text\n", "markdown");
        QCOMPARE(md.size(), 2);
        QCOMPARE(md[0].kind, SyntaxToken::Keyword);
        QCOMPARE(md[0].length, 7);
        QCOMPARE(md[1].kind, SyntaxToken::String);
        QCOMPARE(md[1].start, 15);
        // Unknown language: plain.
        h.setLanguage("");
        QCOMPARE(colorAt(0, 0), QString());
    }
};

QTEST_MAIN(TestEditor)
#include "test_editor.moc"
