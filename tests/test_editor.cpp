#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "app/EditorController.h"
#include "core/DocumentHighlighter.h"
#include "lsp/LspHost.h"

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

    // Each session keeps its tabs: switching away and back shows them as they were (unsaved
    // text and the current tab too), other sessions start with their own.
    void sessionsKeepTheirTabs()
    {
        QTemporaryDir dir;
        QTemporaryDir other;
        write(dir.filePath("a.txt"), "a\n");
        write(dir.filePath("b.txt"), "b\n");
        write(dir.filePath("c.txt"), "c\n");
        write(other.filePath("x.txt"), "x\n");
        EditorController e;
        e.show("s1", dir.path());
        e.open("a.txt");
        e.open("b.txt");
        e.edit("b edited\n");
        e.setCurrent(0);

        QSignalSpy reloaded(&e, &EditorController::textReloaded);
        e.show("s2", dir.path()); // the same project: its own tabs
        QVERIFY(e.documents().isEmpty());
        QCOMPARE(e.current(), -1);
        QVERIFY(reloaded.size() >= 1);
        e.open("c.txt");

        e.show("s3", other.path()); // another project
        QCOMPARE(e.root(), QDir::cleanPath(other.path()));
        QVERIFY(e.documents().isEmpty());
        e.open("x.txt");

        e.show("s1", dir.path());
        QCOMPARE(e.root(), QDir::cleanPath(dir.path()));
        QCOMPARE(e.documents().size(), 2);
        QCOMPARE(e.path(), QString("a.txt"));
        e.setCurrent(1);
        QCOMPARE(e.text(), QString("b edited\n")); // unsaved text kept
        QVERIFY(e.dirty());

        e.show("s3", other.path());
        QCOMPARE(e.path(), QString("x.txt"));
        e.show("s2", dir.path());
        QCOMPARE(e.path(), QString("c.txt"));

        // Changed on disk while away: an unchanged tab follows, an edited one says so.
        QTest::qWait(1100);
        write(dir.filePath("a.txt"), "a2\n");
        write(dir.filePath("b.txt"), "b2\n");
        e.show("s1", dir.path());
        e.setCurrent(0);
        QCOMPARE(e.text(), QString("a2\n"));
        e.setCurrent(1);
        QCOMPARE(e.text(), QString("b edited\n"));
        QVERIFY(e.changedOnDisk());

        // A draft that became a session keeps its tabs.
        e.show("draft:p", dir.path());
        e.open("c.txt");
        e.renameSession("draft:p", "s4");
        e.show("s1", dir.path());
        e.show("draft:p", dir.path());
        QVERIFY(e.documents().isEmpty()); // a new draft starts empty
        e.show("s4", dir.path());
        QCOMPARE(e.path(), QString("c.txt"));

        // A deleted session's tabs go, also the one on screen.
        e.forgetSession("s2");
        e.show("s2", dir.path());
        QVERIFY(e.documents().isEmpty());
        e.show("s4", dir.path());
        e.forgetSession("s4");
        e.show("s1", dir.path());
        e.show("s4", dir.path());
        QVERIFY(e.documents().isEmpty());

        // Its folder changed while away (a sandbox made): the old tabs do not apply.
        e.show("s1", dir.path());
        QCOMPARE(e.documents().size(), 2);
        e.show("s3", other.path());
        e.show("s1", other.path());
        QVERIFY(e.documents().isEmpty());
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

        // Marks (search matches): a background on top of the colours, cleared again.
        auto markAt = [&](int block, int pos) {
            const QTextBlock b = doc.findBlockByNumber(block);
            for (const QTextLayout::FormatRange &r : b.layout()->formats())
                if (pos >= r.start && pos < r.start + r.length &&
                    r.format.hasProperty(QTextFormat::BackgroundBrush))
                    return r.format.background().color().name();
            return QString();
        };
        const int returnAt = doc.findBlockByNumber(2).position();
        h.setMarks({4, returnAt + 7}, 1, QColor("#123456")); // "a" in line 1 and line 3
        QTRY_COMPARE(markAt(2, 7), QString("#123456"));
        QCOMPARE(markAt(0, 4), QString("#123456"));
        QCOMPARE(markAt(0, 0), QString());
        QCOMPARE(colorAt(2, 0), QString("#ff0000")); // syntax colours stay
        h.setMarks({1}, 2, QColor("#123456"));       // "nt" inside the token "int"
        QTRY_COMPARE(markAt(0, 1), QString("#123456"));
        QCOMPARE(colorAt(0, 1), QString("#ff00ff")); // keeps the token's colour
        QCOMPARE(colorAt(0, 0), QString("#ff00ff"));
        QCOMPARE(markAt(0, 0), QString());
        h.setMarks({}, 0, {});
        QCOMPARE(markAt(0, 4), QString());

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

    void highlightsLongHtmlToTheEnd()
    {
        // As the editor does it: language first, then the file's text; many slices.
        QString page;
        for (int i = 0; i < 120; ++i)
            page += "<div class=\"a\">\n  <style>\n    body { margin: 0; }\n  </style>\n  "
                    "<p>x</p>\n</div>\n";
        QTextDocument doc;
        DocumentHighlighter h(&doc);
        h.setColors({{"keyword", QColor("#ff0000")}, {"punctuation", QColor("#00ff00")}});
        h.setLanguage("html");
        doc.setPlainText(page);
        auto coloured = [&](int block) {
            return !doc.findBlockByNumber(block).layout()->formats().isEmpty();
        };
        QTRY_VERIFY(coloured(doc.blockCount() - 2)); // the last tag line, after all slices
        int bare = 0;
        for (int b = 0; b < doc.blockCount() - 1; ++b)
            if (doc.findBlockByNumber(b).text().contains('<') && !coloured(b))
                ++bare;
        QCOMPARE(bare, 0);
    }

    void htmlColoursEmbeddedCssAndScript()
    {
        const QString page = "<style>\n  body { color: #fff; }\n</style>\n"
                             "<script>\n  const n = 42;\n</script>\n<p>x</p>";
        auto kindAt = [&](const QString &word) {
            const int at = int(page.indexOf(word));
            for (const SyntaxToken &t : tokenize(page, "html"))
                if (t.start <= at && at < t.start + t.length)
                    return int(t.kind);
            return -1;
        };
        QCOMPARE(kindAt("{"), int(SyntaxToken::Punctuation)); // CSS
        QCOMPARE(kindAt("const"), int(SyntaxToken::Keyword)); // JS keyword
        QCOMPARE(kindAt("42"), int(SyntaxToken::Number));
        QCOMPARE(kindAt("p>x"), int(SyntaxToken::Keyword)); // markup goes on after </script>
    }

    void cssPropertiesAreKeys()
    {
        const QString css = "  .a {\n    z-index: 2;\n    width: min(9px, calc(100% - 7px));\n"
                            "    height: 100%;\n    --muted: #fff;\n  }\n";
        auto kindAt = [&](const QString &word) {
            const int at = int(css.indexOf(word));
            for (const SyntaxToken &t : tokenize(css, "css"))
                if (t.start <= at && at < t.start + t.length)
                    return int(t.kind);
            return -1;
        };
        QCOMPARE(kindAt("z-index"), int(SyntaxToken::Keyword));
        QCOMPARE(kindAt("width"), int(SyntaxToken::Keyword));
        QCOMPARE(kindAt("height"), int(SyntaxToken::Keyword));
        QCOMPARE(kindAt("--muted"), int(SyntaxToken::Keyword));
    }

    // The language server sees the editor's unsaved text: its diagnostics, hover and
    // definition follow what is typed, not what is on disk.
    void languageServer()
    {
        if (QStandardPaths::findExecutable("pyright-langserver").isEmpty())
            QSKIP("pyright is not installed");
        QTemporaryDir dir;
        const QString root = QDir::cleanPath(dir.path());
        write(root + "/lib.py", "def greet(name: str) -> str:\n    return 'hi ' + name\n");
        write(root + "/main.py", "from lib import greet\n\nprint(greet('a'))\n");
        LspHost host(dir.filePath("none.json"));
        EditorController e;
        e.setLspHost(&host);
        e.setRoot(root);
        QCOMPARE(e.open("main.py"), 0);
        QTRY_COMPARE_WITH_TIMEOUT(e.lspState(), QString("ready"), 60000);
        QVERIFY(e.diagnostics().isEmpty());

        // Typed, not saved: a name that does not exist on line 4.
        e.edit("from lib import greet\n\nprint(greet('a'))\nprint(missing)\n");
        QTRY_VERIFY_WITH_TIMEOUT(!e.diagnostics().isEmpty(), 30000);
        const QVariantMap d = e.diagnostics().first().toMap();
        QCOMPARE(d.value("line").toInt(), 3);
        QCOMPARE(d.value("character").toInt(), 6);
        QCOMPARE(d.value("endCharacter").toInt(), 13); // "missing"
        QVERIFY(d.value("message").toString().contains("missing"));

        QSignalSpy hovered(&e, &EditorController::hoverReady);
        e.hover(2, 7); // greet
        QVERIFY(hovered.wait(15000));
        QVERIFY2(hovered.first().at(2).toString().contains("str"),
                 qPrintable(hovered.first().at(2).toString()));

        QSignalSpy revealed(&e, &EditorController::revealPosition);
        e.gotoDefinition(2, 7);
        QVERIFY(revealed.wait(15000));
        QCOMPARE(e.path(), QString("lib.py"));
        QCOMPARE(revealed.first().at(0).toInt(), 0);
        QCOMPARE(revealed.first().at(1).toInt(), 4); // def |greet
        host.stopAll();
    }
};

QTEST_MAIN(TestEditor)
#include "test_editor.moc"
