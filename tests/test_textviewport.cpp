#include <QQuickTextDocument>
#include <QTextDocument>
#include <QtQuick/private/qquicktextedit_p.h>
#include <QtTest>

#include "ui/TextViewport.h"

using skyrix::qml::TextViewport;

// TextViewport::load: a long text goes into the text edit piece by piece, whole and exact.
class TestTextViewport : public QObject {
    Q_OBJECT

    static QString lines(int n, const QString &eol)
    {
        QStringList out;
        for (int i = 0; i < n; ++i)
            out << QStringLiteral("    int value_%1 = compute(alpha, beta, gamma); // line %1")
                       .arg(i);
        return out.join(eol);
    }

private slots:
    void longTextArrivesInPieces()
    {
        for (const QString &eol : {QStringLiteral("\n"), QStringLiteral("\r\n")}) {
            QQuickTextEdit edit;
            TextViewport vp;
            vp.setText(&edit);
            QTextDocument *doc = edit.textDocument()->textDocument();
            QSignalSpy loaded(&vp, &TextViewport::loaded);
            const QString text = lines(6000, eol);
            vp.load(text);
            QVERIFY(vp.loading()); // the rest comes in later frames
            QVERIFY(doc->blockCount() < 6000);
            QVERIFY(loaded.wait(10000));
            QVERIFY(!vp.loading());
            // Every line once: a "\r\n" split between two pieces made an extra empty line.
            QCOMPARE(doc->blockCount(), 6000);
            QCOMPARE(doc->toPlainText(), lines(6000, QStringLiteral("\n")));
            // Loading is not an edit: nothing to undo.
            QVERIFY(!doc->isUndoAvailable());
            QVERIFY(doc->isUndoRedoEnabled());
        }
    }

    void shortTextAtOnceAndANewLoadWins()
    {
        QQuickTextEdit edit;
        TextViewport vp;
        vp.setText(&edit);
        QSignalSpy loaded(&vp, &TextViewport::loaded);
        vp.load(QStringLiteral("small"));
        QCOMPARE(loaded.count(), 1);
        QVERIFY(!vp.loading());
        QCOMPARE(edit.text(), QStringLiteral("small"));

        vp.load(lines(6000, QStringLiteral("\n")));
        QVERIFY(vp.loading());
        vp.load(QStringLiteral("other file")); // a tab switch while the first still loads
        QVERIFY(!vp.loading());
        QTest::qWait(100);
        QCOMPARE(edit.text(), QStringLiteral("other file"));
    }
};

QTEST_MAIN(TestTextViewport)
#include "test_textviewport.moc"
