#include <QtTest>

#include "core/CommandOutput.h"

using skyrix::CommandOutput;

class TestCommandOutput : public QObject {
    Q_OBJECT
private slots:
    void linesAndCarriageReturn()
    {
        CommandOutput t;
        t.feed(QByteArray("Downloading\n 10%\r 55%\r100%\ndone\r\n"));
        QCOMPARE(t.text(), QString("Downloading\n100%\ndone"));
    }

    void shorterRewriteKeepsTheRestUntilErased()
    {
        CommandOutput t;
        t.feed(QString("[#####     ] 50%\r[###"));
        QCOMPARE(t.text(), QString("[#####     ] 50%")); // the rest stays until erased
        t.feed(QString("\x1b[K"));
        QCOMPARE(t.text(), QString("[###"));
        t.feed(QString("\r\x1b[2Kok"));
        QCOMPARE(t.text(), QString("ok"));
    }

    void escapeSequencesDropped()
    {
        CommandOutput t;
        t.feed(QByteArray("\x1b[1;32mPASS\x1b[0m test\n\x1b]0;title\x07next\x1b]8;;url\x1b\\link"));
        QCOMPARE(t.text(), QString("PASS test\nnextlink"));
    }

    void utf8SplitAcrossChunks()
    {
        CommandOutput t;
        const QByteArray s = QString("žluťoučký").toUtf8();
        for (char c : s)
            t.feed(QByteArray(1, c));
        QCOMPARE(t.text(), QString("žluťoučký"));
    }

    void backspaceAndControls()
    {
        CommandOutput t;
        t.feed(QString("ab\bc\a\td"));
        QCOMPARE(t.text(), QString("ac\td"));
    }

    void keepsTheEnd()
    {
        CommandOutput t(20);
        for (int i = 0; i < 10; ++i)
            t.feed(QString("line %1\n").arg(i));
        QVERIFY(t.text().startsWith(QString("…\n")));
        QVERIFY(t.text().endsWith(QString("line 9")));
        QVERIFY(t.text().size() <= 24);
        CommandOutput endless(10);
        endless.feed(QString(50, QLatin1Char('x')));
        QCOMPARE(endless.text(), QString("…\n") + QString(10, QLatin1Char('x')));
        QVERIFY(CommandOutput().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestCommandOutput)
#include "test_commandoutput.moc"
