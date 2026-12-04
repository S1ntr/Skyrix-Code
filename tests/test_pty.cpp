#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "platform/Pty.h"

using namespace skyrix;

class TestPty : public QObject {
    Q_OBJECT

    static QString shell(QStringList &args, const QString &command)
    {
#ifdef Q_OS_WIN
        args = {"/d", "/c", command};
        return qEnvironmentVariable("COMSPEC", "cmd.exe");
#else
        args = {"-c", command};
        return "/bin/sh";
#endif
    }

private slots:
    void runsAndReadsOutput()
    {
        QTemporaryDir dir;
        auto pty = IPty::create();
        QByteArray out;
        connect(pty.get(), &IPty::output, this, [&](const QByteArray &d) { out += d; });
        QSignalSpy done(pty.get(), &IPty::finished);
        QStringList args;
        const QString program = shell(args, "echo skyrix-pty");
        QVERIFY(pty->start(program, args, dir.path(), QProcessEnvironment::systemEnvironment(), 80,
                           24));
        QVERIFY(done.wait(15000));
        QTRY_VERIFY_WITH_TIMEOUT(out.contains("skyrix-pty"), 5000);
        QCOMPARE(done.first().at(0).toInt(), 0);
        QVERIFY(!pty->running());
    }

    void inputReachesTheProgram()
    {
        auto pty = IPty::create();
        QByteArray out;
        connect(pty.get(), &IPty::output, this, [&](const QByteArray &d) { out += d; });
        QSignalSpy done(pty.get(), &IPty::finished);
#ifdef Q_OS_WIN
        const QString program = qEnvironmentVariable("COMSPEC", "cmd.exe");
        const QStringList args{"/d", "/q"};
        const QByteArray line = "echo typed-%COMSPEC:~0,0%line\r\nexit\r\n";
#else
        const QString program = "/bin/sh";
        const QStringList args;
        const QByteArray line = "echo typed-''line\nexit\n";
#endif
        QVERIFY(pty->start(program, args, QDir::tempPath(),
                           QProcessEnvironment::systemEnvironment(), 100, 30));
        pty->resize(120, 40);
        pty->write(line);
        QVERIFY(done.wait(15000));
        QTRY_VERIFY_WITH_TIMEOUT(out.contains("typed-line"), 5000);
    }

    void killEndsIt()
    {
        auto pty = IPty::create();
        QSignalSpy done(pty.get(), &IPty::finished);
        QStringList args;
#ifdef Q_OS_WIN
        const QString program = shell(args, "ping -n 30 127.0.0.1 > nul");
#else
        const QString program = shell(args, "sleep 30");
#endif
        QVERIFY(pty->start(program, args, QDir::tempPath(),
                           QProcessEnvironment::systemEnvironment(), 80, 24));
        QTest::qWait(300);
        QVERIFY(pty->running());
        pty->kill();
        QVERIFY(done.wait(10000));
        QVERIFY(!pty->running());
    }
};

QTEST_GUILESS_MAIN(TestPty)
#include "test_pty.moc"
