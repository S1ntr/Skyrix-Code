#include <QTemporaryDir>
#include <QtTest>

#include "platform/SearchPath.h"

using namespace skyrix;

class TestSearchPath : public QObject {
    Q_OBJECT

    static QString joined(const QStringList &dirs) { return dirs.join(QDir::listSeparator()); }

private slots:
    void leavesOutRefusedFolders()
    {
        const QString path = joined({"/a", "/bad", "", "/b", "\"/bad\"", "/c"});
        const QString out =
            cleanSearchPath(path, [](const QString &dir) { return dir != QLatin1String("/bad"); });
        // Order and empty entries stay; a quoted entry is judged by the folder inside.
        QCOMPARE(out, joined({"/a", "", "/b", "/c"}));
    }

    void keepsEverythingUsable()
    {
        const QString path = joined({"/a", "/b"});
        QCOMPARE(cleanSearchPath(path, [](const QString &) { return true; }), path);
        QCOMPARE(cleanSearchPath(QString(), [](const QString &) { return false; }), QString());
    }

    void ordinaryFoldersAreSearchable()
    {
        QTemporaryDir dir;
        QVERIFY(searchableDir(dir.path()));
        QVERIFY(searchableDir(QString())); // nothing to judge
        // Missing folders are harmless to programs searching PATH (and may appear later).
        QVERIFY(searchableDir(dir.filePath(QStringLiteral("missing"))));
    }

#ifdef Q_OS_WIN
    void junctionsFollowWhatTheSystemAllows()
    {
        // A junction the system lets us through stays; whether it does depends on the
        // machine's policy, so the answer must match an actual look inside.
        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("target"));
        const QString link = dir.filePath(QStringLiteral("link"));
        QVERIFY(QDir().mkpath(target));
        QProcess p;
        p.start(QStringLiteral("cmd.exe"),
                {QStringLiteral("/d"), QStringLiteral("/c"), QStringLiteral("mklink"),
                 QStringLiteral("/J"), QDir::toNativeSeparators(link),
                 QDir::toNativeSeparators(target)});
        QVERIFY(p.waitForFinished(10000));
        if (p.exitCode() != 0)
            QSKIP("mklink /J unavailable");
        QFile marker(target + QStringLiteral("/marker"));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.close();
        const bool enters = QFileInfo::exists(link + QStringLiteral("/marker"));
        QCOMPARE(searchableDir(link), enters);
    }
#endif
};

QTEST_GUILESS_MAIN(TestSearchPath)
#include "test_searchpath.moc"
