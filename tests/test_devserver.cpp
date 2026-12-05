#include <QFile>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QtTest>

#include "core/DevServer.h"

using namespace skyrix;

namespace {

void write(const QString &path, const QByteArray &text)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

QList<int> ports(const QList<DevServerCandidate> &c)
{
    QList<int> out;
    for (const DevServerCandidate &x : c)
        out << x.port;
    return out;
}

} // namespace

class TestDevServer : public QObject {
    Q_OBJECT

private slots:
    void projectPortsComeFirst()
    {
        QTemporaryDir dir;
        write(dir.filePath("package.json"),
              R"({"scripts": {"build": "vite build", "preview": "vite preview --port 4173",
                              "dev": "vite --port=5199"},
                  "devDependencies": {"vite": "^6", "storybook": "^8"}})");
        write(dir.filePath(".env"), "API=x\nPORT=7001\n");
        const QList<int> p = ports(DevServerDetector::candidates(dir.path()));
        // dev script, then other scripts, then .env, then framework defaults, then common.
        QCOMPARE(p.mid(0, 5), QList<int>({5199, 4173, 7001, 5173, 6006}));
        QVERIFY(p.contains(3000));
        QCOMPARE(p.count(5173), 1); // no duplicates
        QCOMPARE(DevServerDetector::candidates(dir.path()).first().reason,
                 QStringLiteral("package.json “dev”"));
    }

    void otherStacks()
    {
        QTemporaryDir dir;
        write(dir.filePath("manage.py"), "");
        write(dir.filePath("vite.config.ts"), "export default { server: { port: 5500 } }");
        const QList<DevServerCandidate> c = DevServerDetector::candidates(dir.path());
        QCOMPARE(ports(c).mid(0, 2), QList<int>({5500, 8000}));
        // Named by the project or its framework: any listener counts. The rest are guesses
        // that must serve a web page.
        QVERIFY(!c[0].guess && !c[1].guess);
        QVERIFY(c.last().guess);
    }

    void findsAServerListeningOnIpv6Only()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHostIPv6, 0));
        QTemporaryDir dir;
        write(dir.filePath("package.json"),
              QStringLiteral(R"({"scripts": {"dev": "vite --port %1"}})")
                  .arg(server.serverPort())
                  .toUtf8());
        DevServerDetector detector;
        QString url, reason;
        bool done = false;
        detector.detect(dir.path(), [&](const QString &u, const QString &r) {
            url = u;
            reason = r;
            done = true;
        });
        QVERIFY(QTest::qWaitFor([&] { return done; }, 5000));
        QCOMPARE(url, QStringLiteral("http://localhost:%1/").arg(server.serverPort()));
        QCOMPARE(reason, QStringLiteral("package.json “dev”"));
    }

    void nothingRunning()
    {
        // A port that was just free: nothing listens there now.
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const quint16 port = probe.serverPort();
        probe.close();
        QTemporaryDir dir;
        write(dir.filePath("package.json"),
              QStringLiteral(R"({"scripts": {"dev": "x --port %1"}})").arg(port).toUtf8());
        DevServerDetector detector;
        bool done = false;
        QString url = "unset";
        detector.detect(dir.path(), [&](const QString &u, const QString &) {
            url = u;
            done = true;
        });
        QVERIFY(QTest::qWaitFor([&] { return done; }, 5000));
        // Either nothing at all, or some other common dev port that happens to be in use
        // on this machine, but never the free one.
        QVERIFY(url != QStringLiteral("http://localhost:%1/").arg(port));
    }
};

QTEST_GUILESS_MAIN(TestDevServer)
#include "test_devserver.moc"
