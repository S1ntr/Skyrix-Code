#include <QtTest>

#include "core/TerminalText.h"
#include "core/VtScreen.h"

using namespace skyrix;
using namespace skyrix::terminaltext;

namespace {

QStringList targets(const QString &text)
{
    QStringList out;
    for (const Link &l : links(text)) {
        QString s = text.mid(l.start, l.length) + QStringLiteral(" -> ") + l.target;
        if (l.line)
            s += QStringLiteral(" @%1:%2").arg(l.line).arg(l.column);
        if (l.url)
            s += QStringLiteral(" [url]");
        out << s;
    }
    return out;
}

} // namespace

class TestTerminalText : public QObject {
    Q_OBJECT

private slots:
    void findsAcrossScrollbackWithSmartCase()
    {
        VtScreen screen(40, 4, 100);
        for (int i = 0; i < 10; ++i)
            screen.feed(QStringLiteral("line %1 Error here\r\n").arg(i).toUtf8());
        screen.feed("an error, ERROR and error\r\n");
        QList<Match> all = find(screen, "error");
        QCOMPARE(all.size(), 13); // 10 + 3, any case
        QCOMPARE(all.first().line, 0);
        QCOMPARE(all.first().column, 7);
        QCOMPARE(all.first().length, 5);
        QCOMPARE(find(screen, "ERROR").size(), 1); // a capital: exact
        QCOMPARE(find(screen, "Error").size(), 10);
        QVERIFY(find(screen, "").isEmpty());
        QCOMPARE(find(screen, "error", 4).size(), 4);
    }

    void wideCharactersMapToCells()
    {
        VtScreen screen(20, 2, 10);
        screen.feed("ab\xe4\xb8\xad"
                    "cd"); // ab中cd: 中 takes two cells
        const LineText lt = lineText(screen.line(screen.scrollbackSize()));
        QCOMPARE(lt.text, QString::fromUtf8("ab\xe4\xb8\xad"
                                            "cd"));
        QCOMPARE(lt.columns, QList<int>({0, 1, 2, 4, 5}));
        const QList<Match> m = find(screen, "cd");
        QCOMPARE(m.size(), 1);
        QCOMPARE(m[0].column, 4);
        const QList<Match> wide = find(screen, QString::fromUtf8("\xe4\xb8\xad"));
        QCOMPARE(wide[0].column, 2);
        QCOMPARE(wide[0].length, 2);
    }

    void urls()
    {
        QCOMPARE(targets("see https://example.com/docs, then"),
                 QStringList({"https://example.com/docs -> https://example.com/docs [url]"}));
        QCOMPARE(targets("(http://localhost:5173/)."),
                 QStringList({"http://localhost:5173/ -> http://localhost:5173/ [url]"}));
        QCOMPARE(targets("https://en.wikipedia.org/wiki/Foo_(bar) ok").first(),
                 QStringLiteral("https://en.wikipedia.org/wiki/Foo_(bar) -> "
                                "https://en.wikipedia.org/wiki/Foo_(bar) [url]"));
        // A path inside a URL is not a second link.
        QCOMPARE(targets("https://x.dev/src/main.cpp").size(), 1);
    }

    void pathsWithPositions()
    {
        QCOMPARE(targets("src/main.cpp:42:7: error: x"),
                 QStringList({"src/main.cpp:42:7 -> src/main.cpp @42:7"}));
        QCOMPARE(targets(R"(C:\proj\a.cpp(12,3): warning C4100)"),
                 QStringList({R"(C:\proj\a.cpp(12,3) -> C:\proj\a.cpp @12:3)"}));
        QCOMPARE(targets("  at ./build.sh line"), QStringList({"./build.sh -> ./build.sh"}));
        QCOMPARE(targets("edit /etc/hosts."), QStringList({"/etc/hosts -> /etc/hosts"}));
        QCOMPARE(targets("main.cpp:10 failed"), QStringList({"main.cpp:10 -> main.cpp @10:0"}));
        QCOMPARE(targets("~/notes/todo.md"), QStringList({"~/notes/todo.md -> ~/notes/todo.md"}));
    }

    void notPaths()
    {
        QVERIFY(targets("read and/or write").isEmpty());
        QVERIFY(targets("version 1.2.3 and 4/5").isEmpty());
        QVERIFY(targets("just words here").isEmpty());
        QVERIFY(targets("main.cpp without a line").isEmpty()); // bare name: only with :line
    }
};

QTEST_GUILESS_MAIN(TestTerminalText)
#include "test_terminal_text.moc"
