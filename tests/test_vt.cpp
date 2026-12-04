#include <QtTest>

#include "core/VtScreen.h"

using namespace skyrix;

class TestVt : public QObject {
    Q_OBJECT

    static QString row(const VtScreen &s, int r)
    {
        QString out;
        for (const VtCell &c : s.line(s.scrollbackSize() + r).cells)
            if (c.width != 0)
                out += QString::fromUcs4(&c.ch, 1);
        while (out.endsWith(' '))
            out.chop(1);
        return out;
    }

private slots:
    void printsAndWraps()
    {
        VtScreen s(5, 3);
        s.feed("abcdefg");
        QCOMPARE(row(s, 0), QString("abcde"));
        QCOMPARE(row(s, 1), QString("fg"));
        QVERIFY(s.line(s.scrollbackSize()).wrapped);
        QCOMPARE(s.text(0, 0, 1, 1), QString("abcdefg")); // soft wrap joined
    }

    void controlsAndCursor()
    {
        VtScreen s(10, 4);
        s.feed("one\r\ntwo\r\n\x1b[1;5Hx");
        QCOMPARE(row(s, 0), QString("one x"));
        QCOMPARE(row(s, 1), QString("two"));
        s.feed("\x1b[2J\x1b[Habc\b\bX");
        QCOMPARE(row(s, 0), QString("aXc"));
        QCOMPARE(row(s, 1), QString());
        s.feed("\x1b[2;3Hq\x1b[K\x1b[1;1H\x1b[2K");
        QCOMPARE(row(s, 0), QString());
        QCOMPARE(s.cursorRow(), 0);
    }

    void scrollsIntoScrollback()
    {
        VtScreen s(4, 2, 10);
        s.feed("a\r\nb\r\nc\r\nd");
        QCOMPARE(s.scrollbackSize(), 2);
        QCOMPARE(row(s, 0), QString("c"));
        QCOMPARE(row(s, 1), QString("d"));
        QCOMPARE(s.text(0, 0, 3, 0), QString("a\nb\nc\nd"));
        VtScreen limited(4, 2, 1);
        limited.feed("a\r\nb\r\nc\r\nd");
        QCOMPARE(limited.scrollbackSize(), 1);
    }

    void colorsAndAttributes()
    {
        VtScreen s(10, 2);
        s.feed("\x1b[1;31mR\x1b[0m\x1b[38;5;200mP\x1b[38;2;1;2;3;48;5;4mT\x1b[0mN");
        const auto &c = s.line(0).cells;
        QCOMPARE(c[0].fg, 0x1000001u);
        QVERIFY(c[0].attrs & VtScreen::Bold);
        QCOMPARE(c[1].fg, 0x1000000u | 200u);
        QCOMPARE(c[2].fg, 0x2000000u | (1u << 16) | (2u << 8) | 3u);
        QCOMPARE(c[2].bg, 0x1000004u);
        QCOMPARE(c[3].fg, 0u);
        QCOMPARE(c[3].attrs, uint8_t(0));
    }

    void splitUtf8AndWide()
    {
        VtScreen s(6, 2);
        const QByteArray e = QString::fromUtf8("é").toUtf8();
        s.feed(e.left(1));
        s.feed(e.mid(1));
        s.feed(QString::fromUtf8("漢x").toUtf8());
        QCOMPARE(row(s, 0), QString::fromUtf8("é漢x"));
        QCOMPARE(s.cursorColumn(), 4); // é=1, 漢=2, x=1
    }

    void alternateScreenRestoresMain()
    {
        VtScreen s(6, 3);
        s.feed("main");
        s.feed("\x1b[?1049h\x1b[Halt");
        QVERIFY(s.alternateScreen());
        QCOMPARE(row(s, 0), QString("alt"));
        s.feed("\x1b[?1049l");
        QVERIFY(!s.alternateScreen());
        QCOMPARE(row(s, 0), QString("main"));
        QCOMPARE(s.cursorColumn(), 4);
    }

    void scrollRegionAndInsertDelete()
    {
        VtScreen s(4, 4);
        s.feed("1\r\n2\r\n3\r\n4");
        s.feed("\x1b[2;3r\x1b[3;1H\n"); // scroll rows 2-3 only
        QCOMPARE(row(s, 0), QString("1"));
        QCOMPARE(row(s, 1), QString("3"));
        QCOMPARE(row(s, 2), QString());
        QCOMPARE(row(s, 3), QString("4"));
        QCOMPARE(s.scrollbackSize(), 0);
        s.feed("\x1b[r\x1b[1;1Habcd\x1b[1;2H\x1b[P");
        QCOMPARE(row(s, 0), QString("acd"));
        s.feed("\x1b[@");
        QCOMPARE(row(s, 0), QString("a cd"));
    }

    void modesTitleAndReplies()
    {
        VtScreen s(10, 3);
        QByteArray reply;
        QString title;
        s.onReply = [&](const QByteArray &b) { reply += b; };
        s.onTitle = [&](const QString &t) { title = t; };
        s.feed("\x1b[2;4H\x1b[6n");
        QCOMPARE(reply, QByteArray("\x1b[2;4R"));
        s.feed("\x1b]0;my title\x07");
        QCOMPARE(title, QString("my title"));
        s.feed("\x1b]2;two\x1b\\");
        QCOMPARE(title, QString("two"));
        s.feed("\x1b[?25l\x1b[?2004h\x1b[?1h\x1b[?1006h\x1b[?1000h");
        QVERIFY(!s.cursorVisible());
        QVERIFY(s.bracketedPaste() && s.applicationCursorKeys() && s.sgrMouse());
        QCOMPARE(s.mouseMode(), 1000);
        // Unknown sequences and DCS strings are swallowed without printing.
        s.feed("\x1b[H\x1b[2J");
        s.feed("\x1bP1$r0m\x1b\\");
        QCOMPARE(row(s, 0), QString());
        s.feed("\x1b(B");
        QCOMPARE(row(s, 0), QString());
        s.feed("ok\x1b[?9999z");
        QCOMPARE(row(s, 0), QString("ok"));
    }

    void resizeKeepsContent()
    {
        VtScreen s(6, 3, 10);
        s.feed("a\r\nb\r\nc");
        s.resize(4, 2);
        QCOMPARE(s.rows(), 2);
        QCOMPARE(s.columns(), 4);
        QCOMPARE(row(s, 1), QString("c"));
        QCOMPARE(s.scrollbackSize(), 1);
        s.resize(4, 3);
        QCOMPARE(row(s, 0), QString("a"));
        QCOMPARE(s.cursorRow(), 2);
    }
};

QTEST_GUILESS_MAIN(TestVt)
#include "test_vt.moc"
