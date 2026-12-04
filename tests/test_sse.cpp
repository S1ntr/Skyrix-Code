#include <QtTest>

#include "providers/SseParser.h"

using skyrix::SseEvent;
using skyrix::SseParser;

class TestSse : public QObject {
    Q_OBJECT
private slots:
    void basicAndMultiline()
    {
        SseParser p;
        const auto ev = p.feed("event: a\ndata: one\ndata: two\n\n: comment\ndata: x\n\n");
        QCOMPARE(ev.size(), 2);
        QCOMPARE(ev[0].event, QStringLiteral("a"));
        QCOMPARE(ev[0].data, QByteArray("one\ntwo"));
        QCOMPARE(ev[1].event, QString());
        QCOMPARE(ev[1].data, QByteArray("x"));
    }

    void lineEndings()
    {
        SseParser crlf, cr, lf;
        const auto a = crlf.feed("event: e\r\ndata: d\r\n\r\n");
        const auto b = cr.feed("event: e\rdata: d\r\r");
        const auto c = lf.feed("event: e\ndata: d\n\n");
        QCOMPARE(a, c);
        QCOMPARE(b, c);
        QCOMPARE(c.size(), 1);
    }

    void byteByByteEqualsWhole()
    {
        QFile f(QFINDTESTDATA("fixtures/anthropic_tool_turn.sse"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray all = f.readAll();
        SseParser whole;
        const auto expected = whole.feed(all);
        SseParser bytes;
        QList<SseEvent> got;
        for (char c : all)
            got += bytes.feed(QByteArray(1, c));
        QCOMPARE(got, expected);
        QCOMPARE(expected.size(), 17);
    }

    void utf8SplitAcrossChunks()
    {
        const QByteArray text = QStringLiteral("data: žluťoučký — kůň\n\n").toUtf8();
        SseParser p;
        QList<SseEvent> got;
        for (qsizetype i = 0; i < text.size(); i += 3)
            got += p.feed(text.mid(i, 3));
        QCOMPARE(got.size(), 1);
        QCOMPARE(QString::fromUtf8(got[0].data), QStringLiteral("žluťoučký — kůň"));
    }

    void finishFlushesPending()
    {
        SseParser p;
        QVERIFY(p.feed("data: tail").isEmpty());
        const auto ev = p.finish();
        QCOMPARE(ev.size(), 1);
        QCOMPARE(ev[0].data, QByteArray("tail"));
    }
};

QTEST_APPLESS_MAIN(TestSse)
#include "test_sse.moc"
