#include <QtTest>

#include "core/EditPatch.h"
#include "core/SyntaxHighlighter.h"

using namespace skyrix;

namespace {
QStringList linesOf(const QJsonValue &hunk)
{
    QStringList out;
    for (const auto &l : hunk.toObject()["lines"].toArray())
        out << l.toString();
    return out;
}
} // namespace

class TestEditPatch : public QObject {
    Q_OBJECT
private slots:
    void newFileIsAllAdded()
    {
        const QJsonArray p = editPatch("", "a\r\nb\r\n", 0);
        QCOMPARE(p.size(), 1);
        QCOMPARE(linesOf(p[0]), (QStringList{"+a", "+b"}));
        const QList<PatchRow> rows = patchRows(p);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].kind, PatchRow::Added);
        QCOMPARE(rows[0].newLine, 1);
        QCOMPARE(rows[0].oldLine, 0);
        QCOMPARE(rows[1].newLine, 2);
    }

    void editKeepsFileNumbers()
    {
        QStringList l;
        for (int i = 1; i <= 40; ++i)
            l << QString::number(i);
        const QString before = l.join('\n') + '\n';
        l[4] = "five";
        l.removeAt(29); // line 30
        const QJsonArray p = editPatch(before, l.join('\n') + '\n', 1);
        QCOMPARE(p.size(), 2);
        QCOMPARE(linesOf(p[0]), (QStringList{" 4", "-5", "+five", " 6"}));
        const QList<PatchRow> rows = patchRows(p);
        QCOMPARE(rows[1].kind, PatchRow::Removed);
        QCOMPARE(rows[1].oldLine, 5);
        QCOMPARE(rows[2].newLine, 5);
        QCOMPARE(rows[4].kind, PatchRow::Gap);
        QCOMPARE(rows[6].kind, PatchRow::Removed);
        QCOMPARE(rows[6].oldLine, 30);
        QCOMPARE(rows[7].oldLine, 31);
        QCOMPARE(rows[7].newLine, 30);
        QVERIFY(editPatch("same\n", "same\n").isEmpty());
    }

    void unifiedDiffOverFiles()
    {
        const QJsonArray p = patchFromUnifiedDiff(
            "--- a/x.txt\n+++ b/x.txt\n@@ -3,2 +3,2 @@\n k\n-old\n+new\n"
            "--- a/y.txt\n+++ b/y.txt\n@@ -1 +1,2 @@\n z\n+w\n\\ No newline at end of file");
        QCOMPARE(p.size(), 2);
        QCOMPARE(p[0].toObject()["file"].toString(), QString("x.txt"));
        const QList<PatchRow> rows = patchRows(p);
        QCOMPARE(rows[0].kind, PatchRow::File);
        QCOMPARE(rows[2].oldLine, 4);
        QCOMPARE(rows[4].kind, PatchRow::File);
        QCOMPARE(rows[4].text, QString("y.txt"));
        QCOMPARE(rows.last().newLine, 2);
    }

    void longPatchIsCut()
    {
        const QJsonArray p = editPatch("", QString("x\n").repeated(kMaxPatchLines + 25), 0);
        QCOMPARE(linesOf(p[0]).size(), kMaxPatchLines);
        const PatchRow last = patchRows(p).last();
        QCOMPARE(last.kind, PatchRow::Gap);
        QCOMPARE(last.text, QString("25"));
    }

    void claudeCode()
    {
        // A new file, a replaced one, the same text again.
        const QJsonObject write{{"file_path", "a"}, {"content", "n\n"}};
        QCOMPARE(linesOf(cliEditPatch("Write", write, {{"type", "create"}})[0]), QStringList{"+n"});
        const QJsonArray structured{
            QJsonObject{{"oldStart", 9}, {"newStart", 9}, {"lines", QJsonArray{" x", "-y", "+z"}}}};
        const QJsonObject reported{{"type", "update"}, {"structuredPatch", structured}};
        QCOMPARE(patchRows(cliEditPatch("Write", write, reported))[1].oldLine, 10);
        QVERIFY(cliEditPatch("Write", write, {{"type", "update"}}).isEmpty());
        // An edit by what was reported, else by its input (numbers unknown).
        const QJsonObject edit{{"old_string", "a\nb"}, {"new_string", "a\nc"}};
        QCOMPARE(patchRows(cliEditPatch("Edit", edit, {{"structuredPatch", structured}})).size(),
                 3);
        const QList<PatchRow> rows = patchRows(cliEditPatch("Edit", edit));
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows[1].kind, PatchRow::Removed);
        QCOMPARE(rows[1].oldLine, 0);
        const QJsonObject multi{{"edits", QJsonArray{edit, edit}}};
        QCOMPARE(cliEditPatch("MultiEdit", multi).size(), 2);
        QVERIFY(cliEditPatch("Bash", {{"command", "ls"}}).isEmpty());
        QVERIFY(reportedEdit({{"stdout", "x"}}).isEmpty());
        QVERIFY(reportedEdit({{"structuredPatch", structured}, {"originalFile", "big"}})
                    .value("originalFile")
                    .isUndefined());
    }

    void codexPatch()
    {
        QCOMPARE(linesOf(cliEditPatch("apply_patch", {{"diff", "-a\n+b"}})[0]),
                 (QStringList{"-a", "+b"}));
        const QJsonArray stored = editPatch("a\n", "b\n");
        QCOMPARE(cliEditPatch("apply_patch", {{"patch", stored}}), stored);
    }

    void coloursLineByLine()
    {
        SyntaxColors c;
        c.text = "#t";
        c.comment = "#c";
        const QStringList h = highlightLines({"int a; /* one", "two */ b", ""}, "cpp", c);
        QCOMPARE(h.size(), 3);
        QVERIFY(h[0].contains("#c"));
        QVERIFY(h[1].contains("#c"));
        QVERIFY(h[2].isEmpty());
        QCOMPARE(highlightLines({"<b>"}, "", c).size(), 1);
        QVERIFY(highlightLines({"<b>"}, "", c)[0].contains("&lt;b&gt;"));
    }
};

QTEST_MAIN(TestEditPatch)
#include "test_editpatch.moc"
