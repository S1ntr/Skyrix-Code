#include <QQuickTextDocument>
#include <QQuickWindow>
#include <QTextDocument>
#include <QtQuick/private/qquicktextedit_p.h>
#include <QtTest>

#include "core/DocumentHighlighter.h"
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

    // A code panel as the app has it: the text in a clipped view, coloured by the highlighter.
    struct Panel {
        QQuickWindow window;
        QQuickItem *view = new QQuickItem(window.contentItem());
        QQuickTextEdit *edit = new QQuickTextEdit(view);
        TextViewport vp;
        skyrix::DocumentHighlighter *colors;
        Panel()
        {
            window.setColor(Qt::white);
            window.resize(500, 300);
            view->setSize({500, 300});
            view->setClip(true);
            view->setFlag(QQuickItem::ItemIsViewport);
            edit->setWidth(500);
            edit->setTextFormat(QQuickTextEdit::PlainText);
            edit->setWrapMode(QQuickTextEdit::WrapAtWordBoundaryOrAnywhere);
            vp.setText(edit);
            colors = new skyrix::DocumentHighlighter(edit->textDocument()->textDocument());
            colors->setColors({{"keyword", Qt::red}, {"type", Qt::red}, {"comment", Qt::red}});
            colors->setLanguage("cpp");
            window.show();
        }
        // Rows of `height` pixels from the top: which have any ink, and any red.
        static std::pair<int, int> ink(const QImage &img, int top, int height)
        {
            int dark = 0, red = 0;
            for (int y = top; y < std::min(top + height, img.height()); ++y)
                for (int x = 0; x < img.width(); ++x) {
                    const QColor c = img.pixelColor(x, y);
                    dark += c.lightness() < 200;
                    red += c.red() > 200 && c.green() < 120 && c.blue() < 120;
                }
            return {dark, red};
        }
    };

private slots:
    // Opened, a file is there from its first line and in its colours: without a resize or a
    // scroll that would have it drawn again.
    void openedFileIsDrawnWholeAndColoured_data()
    {
        QTest::addColumn<int>("count");
        QTest::addColumn<int>("before");
        QTest::addColumn<bool>("frameBetween");
        for (int before : {0, 40, 900, 6000})
            for (int count : {40, 300, 900, 6000})
                for (bool frame : {false, true})
                    QTest::addRow("%d lines after %d%s", count, before, frame ? ", frame" : "")
                        << count << before << frame;
    }
    void openedFileIsDrawnWholeAndColoured()
    {
        QFETCH(int, count);
        QFETCH(int, before);
        QFETCH(bool, frameBetween);
        Panel p;
        QVERIFY(QTest::qWaitForWindowExposed(&p.window));
        if (before > 0) { // another file was shown, scrolled down
            p.vp.load(lines(before, "\n"));
            QTRY_VERIFY_WITH_TIMEOUT(!p.vp.loading(), 10000);
            p.window.grabWindow();
            p.edit->setY(-std::max(0.0, p.edit->height() - 300));
            QTest::qWait(50);
            p.window.grabWindow();
        }
        p.vp.load(lines(count, "\n"));
        if (frameBetween)
            p.window.grabWindow(); // a frame before the view goes to the top
        p.edit->setY(0);
        QTRY_VERIFY_WITH_TIMEOUT(!p.vp.loading(), 10000);
        QTest::qWait(200);
        const QImage img = p.window.grabWindow();
        const auto [dark, red] = Panel::ink(img, 0, 60);
        QVERIFY2(dark + red > 50, "the first lines are blank");
        QVERIFY2(red > 50, "the first lines have no colours");
        const auto low = Panel::ink(img, 200, 90);
        QVERIFY2(low.second > 50, "the lines below have no colours");
    }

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

int main(int argc, char *argv[])
{
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software); // no GPU needed
    QGuiApplication app(argc, argv);
    TestTextViewport test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_textviewport.moc"
