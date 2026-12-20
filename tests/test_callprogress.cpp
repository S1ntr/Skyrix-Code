#include <QtTest>

#include "core/CallProgress.h"

using namespace skyrix;
using namespace skyrix::callprogress;

class TestCallProgress : public QObject {
    Q_OBJECT

private slots:
    void reading()
    {
        // 40k tokens at 400 t/s: 100 s.
        QCOMPARE(readSeconds(40000, 400), 100.0);
        QCOMPARE(readFraction(40000, 400, 0), 0.0);
        QCOMPARE(readFraction(40000, 400, 50000), 0.5);
        QVERIFY(readFraction(40000, 400, 500000) < 1.0); // late: never "done" before it is
        QVERIFY(readFraction(0, 400, 1000) < 1.0);
        QVERIFY(defaultSpeed(true) < defaultSpeed(false));
    }

    void measuring()
    {
        QCOMPARE(measuredSpeed(40000, 100000), 400.0);
        QCOMPARE(measuredSpeed(500, 100000), 0.0); // too short to say
        QCOMPARE(measuredSpeed(40000, 200), 0.0);  // answered at once
        QCOMPARE(blendSpeed(0, 400), 400.0);       // the first measurement
        QCOMPARE(blendSpeed(400, 0), 400.0);       // nothing measured
        QCOMPARE(blendSpeed(400, 600), 500.0);
        QCOMPARE(blendSpeed(400, 5000), 400.0); // mostly cached: does not count
    }

    void writingAndCompacting()
    {
        QCOMPARE(writeFraction(0, 2000), 0.0);
        const double half = writeFraction(1000, 2000);
        QVERIFY(half > 0.3 && half < 0.5);
        QVERIFY(writeFraction(100000, 2000) < 1.0);
        QVERIFY(writeFraction(10, 0) > 0); // no expectation: still moves

        QCOMPARE(compactFraction(0, 0), 0.0);
        QCOMPARE(compactFraction(0.5, 0), 0.35);
        QVERIFY(qAbs(compactFraction(1, 0) - 0.7) < 1e-9);
        QVERIFY(compactFraction(1, 1) < 1.0);
        QVERIFY(compactFraction(1, 0.5) > compactFraction(1, 0.2));
    }
};

QTEST_GUILESS_MAIN(TestCallProgress)
#include "test_callprogress.moc"
