#include <QTemporaryDir>
#include <QtTest>

#include "core/Mentions.h"

using namespace skyrix;

class TestMentions : public QObject {
    Q_OBJECT

    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }

private slots:
    void parsesTokens()
    {
        const QSet<QString> files = {"src", "src/main.cpp", "a b.txt", "README.md"};
        auto exists = [&](const QString &p) { return files.contains(p); };
        const QString text =
            "look at @src/main.cpp:10-20, and @\"a b.txt\" or (@README.md). mail me@x.com @nope "
            "@src/ @../etc @src/main.cpp";
        const auto m = parseMentions(text, exists);
        QCOMPARE(m.size(), 5);
        QCOMPARE(m[0].path, QString("src/main.cpp"));
        QCOMPARE(m[0].from, 10);
        QCOMPARE(m[0].to, 20);
        QCOMPARE(text.mid(m[0].start, m[0].length), QString("@src/main.cpp:10-20"));
        QCOMPARE(m[1].path, QString("a b.txt"));
        QVERIFY(m[1].quoted);
        QCOMPARE(m[2].path, QString("README.md")); // ")." is not part of it
        QCOMPARE(text.mid(m[2].start, m[2].length), QString("@README.md"));
        QCOMPARE(m[3].path, QString("src")); // folder, trailing slash dropped
        QCOMPARE(m[4].path, QString("src/main.cpp"));
        QCOMPARE(mentionToken("a b.txt"), QString("@\"a b.txt\""));
        QCOMPARE(mentionToken("src/a.cpp"), QString("@src/a.cpp"));
    }

    void limitsFollowTheContextWindow()
    {
        const MentionLimits unknown = mentionLimitsFor(0);
        QCOMPARE(unknown.total, MentionLimits{}.total);
        const MentionLimits big = mentionLimitsFor(1000000);
        QCOMPARE(big.total, MentionLimits{}.total);
        const MentionLimits small = mentionLimitsFor(32000); // 32k tokens: ~32 KB of mentions
        QCOMPARE(small.total, qint64(32000));
        QCOMPARE(small.perFile, qint64(32000));
        QCOMPARE(mentionLimitsFor(100).total, qint64(8) * 1024);
    }

    void buildsAttachments()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        write(root + "/src/a.txt", "one\ntwo\nthree\nfour\n");
        write(root + "/src/b.bin", QByteArray("ab\0cd", 5));
        write(root + "/big.txt", QByteArray(5000, 'x'));
        write(dir.path() + "/../skyrix_outside.txt", "secret");

        MentionLimits lim;
        lim.perFile = 1000;
        const auto a =
            buildAttachments(root,
                             "@src/a.txt @src/a.txt:2-3 @src/b.bin @big.txt @src @src/a.txt "
                             "@../skyrix_outside.txt @src/a.txt:9-9",
                             lim);
        QCOMPARE(a.size(),
                 7 - 1); // the repeated whole-file mention is merged; the outside one is dropped
        QCOMPARE(a[0].content, QString("one\ntwo\nthree\nfour\n"));
        QCOMPARE(a[1].content, QString("two\nthree\n"));
        QCOMPARE(a[1].block(),
                 QString("<file path=\"src/a.txt\" lines=\"2-3\">\ntwo\nthree\n</file>"));
        QVERIFY(a[2].content.isEmpty() && a[2].note.contains("binary"));
        QCOMPARE(a[3].content.size(), 1000);
        QVERIFY(a[3].note.contains("truncated"));
        QVERIFY(a[4].dir);
        QCOMPARE(a[4].content, QString("a.txt\nb.bin\n"));
        QVERIFY(a[5].content.isEmpty() && a[5].note.contains("4 lines"));

        // Total budget: later files are not attached.
        MentionLimits tight;
        tight.total = 10;
        const auto b = buildAttachments(root, "@src/a.txt @big.txt", tight);
        QCOMPARE(b.size(), 2);
        QVERIFY(b[1].content.isEmpty() && !b[1].note.isEmpty());
        QFile::remove(dir.path() + "/../skyrix_outside.txt");
    }
};

QTEST_GUILESS_MAIN(TestMentions)
#include "test_mentions.moc"
