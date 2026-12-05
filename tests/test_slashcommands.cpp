#include <QTemporaryDir>
#include <QtTest>

#include "core/SlashCommands.h"

using namespace skyrix;

class TestSlashCommands : public QObject {
    Q_OBJECT

    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }

private slots:
    void findsProjectBeforeUser()
    {
        QTemporaryDir project, user;
        write(project.filePath(".skyrix/commands/review.md"),
              "---\r\ndescription: \"Review the diff\"\r\nargument-hint: [focus]\r\n---\r\n"
              "Review the current diff. Focus: $ARGUMENTS\r\n");
        write(project.filePath(".claude/commands/review.md"), "older copy");
        write(project.filePath(".claude/commands/Test.md"), "Run the tests.\nThen report.");
        write(user.filePath("review.md"), "user copy");
        write(user.filePath("deploy.md"), "Deploy $1 to $2.");
        write(user.filePath("bad name.md"), "skipped");
        write(user.filePath("empty.md"), "---\ndescription: nothing\n---\n");

        const QList<SlashCommand> all = slashCommands(project.path(), user.path());
        QStringList names;
        for (const SlashCommand &c : all)
            names << c.name;
        QCOMPARE(names, QStringList({"deploy", "review", "test"}));

        const auto review = findSlashCommand("REVIEW", project.path(), user.path());
        QVERIFY(review);
        QCOMPARE(review->scope, QString("project"));
        QCOMPARE(review->description, QString("Review the diff"));
        QCOMPARE(review->argumentHint, QString("[focus]"));
        QCOMPARE(review->body, QString("Review the current diff. Focus: $ARGUMENTS"));
        QCOMPARE(findSlashCommand("test", project.path(), user.path())->description,
                 QString("Run the tests."));
        QVERIFY(!findSlashCommand("missing", project.path(), user.path()));
        QCOMPARE(slashCommands({}, user.path()).size(), 2); // no project: review and deploy
    }

    void expandsArguments()
    {
        SlashCommand c;
        c.body = "Review. Focus: $ARGUMENTS";
        QCOMPARE(expandSlashCommand(c, "  error handling "),
                 QString("Review. Focus: error handling"));
        c.body = "Deploy $1 to $2.";
        QCOMPARE(expandSlashCommand(c, "api staging extra"), QString("Deploy api to staging."));
        QCOMPARE(expandSlashCommand(c, ""), QString("Deploy  to ."));
        c.body = "Run the tests.";
        QCOMPARE(expandSlashCommand(c, "only unit"), QString("Run the tests.\n\nonly unit"));
        QCOMPARE(expandSlashCommand(c, ""), QString("Run the tests."));
    }
};

QTEST_GUILESS_MAIN(TestSlashCommands)
#include "test_slashcommands.moc"
