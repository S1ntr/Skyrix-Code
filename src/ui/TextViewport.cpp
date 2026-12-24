#include "ui/TextViewport.h"

#include <QAbstractTextDocumentLayout>
#include <QElapsedTimer>
#include <QQuickTextDocument>
#include <QQuickWindow>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QtQuick/private/qquicktextedit_p_p.h>

#include <algorithm>
#include <utility>

namespace skyrix::qml {

void TextViewport::setText(QQuickItem *text)
{
    if (text == m_text)
        return;
    disconnect(m_doc);
    disconnect(m_window);
    if (text)
        m_window = connect(text, &QQuickItem::windowChanged, this, &TextViewport::watchWindow);
    watchWindow(text ? text->window() : nullptr);
    if (loading())
        finishLoad(); // the text it was filling is gone
    m_text = text;
    if (auto *edit = qobject_cast<QQuickTextEdit *>(text))
        if (QTextDocument *doc = edit->textDocument()->textDocument())
            m_doc = connect(doc, &QTextDocument::contentsChange, this, &TextViewport::queueLines);
    queueLines();
    emit changed();
}

void TextViewport::queueLines()
{
    // Many changes in one turn (a new text, colouring) need one count.
    if (m_linesQueued)
        return;
    m_linesQueued = true;
    QTimer::singleShot(0, this, [this] {
        m_linesQueued = false;
        redraw();
        updateLines();
    });
}

void TextViewport::redraw()
{
    // The text edit keeps what it drew and starts again only where that began: after a long
    // scrolled text a new one stayed blank above that place, and colours set right after a new
    // text were left out until something else had it drawn again. So what it drew is dropped
    // and all of the view is drawn afresh (of a long text only what is in view).
    auto *edit = qobject_cast<QQuickTextEdit *>(m_text.data());
    if (!edit)
        return;
    m_redraw = true; // carried out right before the frame: other changes until then undo it
    edit->polish();
    edit->update();
}

void TextViewport::beforeFrame()
{
    auto *edit = qobject_cast<QQuickTextEdit *>(m_text.data());
    if (!m_redraw || !edit || !edit->isVisible())
        return;
    m_redraw = false;
    QQuickTextEditPrivate *d = QQuickTextEditPrivate::get(edit);
    d->updateType = QQuickTextEditPrivate::UpdateAll;
    d->renderedRegion = {};
}

void TextViewport::watchWindow(QQuickWindow *window)
{
    disconnect(m_frame);
    if (window)
        m_frame = connect(window, &QQuickWindow::afterAnimating, this, &TextViewport::beforeFrame);
}

void TextViewport::updateLines()
{
    auto *edit = qobject_cast<QQuickTextEdit *>(m_text.data());
    QTextDocument *doc = edit ? edit->textDocument()->textDocument() : nullptr;
    if (!doc || !m_flickable) {
        if (!m_lines.isEmpty()) {
            m_lines.clear();
            emit linesChanged();
        }
        return;
    }
    // The part of the document in view (the text sits at its padding inside the edit).
    const qreal top = m_flickable->property("contentY").toReal() - edit->topPadding();
    const qreal bottom = top + m_flickable->height();
    QAbstractTextDocumentLayout *layout = doc->documentLayout();
    const int at = layout->hitTest(QPointF(0, std::max<qreal>(0, top)), Qt::FuzzyHit);
    QVariantList out;
    for (QTextBlock b = doc->findBlock(std::max(0, at)); b.isValid(); b = b.next()) {
        const QRectF r = layout->blockBoundingRect(b);
        if (r.top() > bottom)
            break;
        if (r.bottom() >= top)
            out.append(QVariantMap{{"n", b.blockNumber() + 1}, {"y", r.top()}});
    }
    const int count = doc->blockCount();
    if (count != m_lineCount) {
        m_lineCount = count;
        emit lineCountChanged();
    }
    if (out != m_lines) {
        m_lines = out;
        emit linesChanged();
    }
}

namespace {
constexpr qsizetype kPieceChars = 16 * 1024; // ~200 lines of code
constexpr qint64 kStepBudgetMs = 6;          // of a 16 ms frame

// Where a piece starting at `from` ends: at a line break at least kPieceChars on, before
// its "\r\n" as a whole (split in two, it would make an extra empty line). Else the end.
qsizetype pieceEnd(const QString &text, qsizetype from)
{
    const qsizetype nl = text.indexOf(QLatin1Char('\n'), from + kPieceChars);
    if (nl < 0)
        return text.size();
    return nl > from && text.at(nl - 1) == QLatin1Char('\r') ? nl - 1 : nl;
}
} // namespace

void TextViewport::load(const QString &text)
{
    auto *edit = qobject_cast<QQuickTextEdit *>(m_text.data());
    QTextDocument *doc = edit ? edit->textDocument()->textDocument() : nullptr;
    if (!doc)
        return;
    const bool wasLoading = loading();
    delete m_loadTimer;
    m_loadTimer = nullptr;
    doc->setUndoRedoEnabled(false); // loading is not an edit to undo
    // The first piece ends at a line break, so every later piece starts with one.
    const qsizetype first = text.size() > 2 * kPieceChars ? pieceEnd(text, 0) : text.size();
    edit->setText(text.left(first));
    if (first >= text.size()) {
        m_pending.clear();
        doc->setUndoRedoEnabled(true);
        if (wasLoading)
            emit loadingChanged();
        emit loaded();
        return;
    }
    m_pending = text;
    m_pendingAt = first;
    m_loadTimer = new QTimer(this);
    m_loadTimer->setInterval(4); // a frame gets drawn between the pieces
    connect(m_loadTimer, &QTimer::timeout, this, &TextViewport::loadStep);
    m_loadTimer->start();
    if (!wasLoading)
        emit loadingChanged();
}

void TextViewport::loadStep()
{
    auto *edit = qobject_cast<QQuickTextEdit *>(m_text.data());
    QTextDocument *doc = edit ? edit->textDocument()->textDocument() : nullptr;
    if (!doc) {
        finishLoad();
        return;
    }
    QElapsedTimer spent;
    spent.start();
    QTextCursor end(doc);
    while (m_pendingAt < m_pending.size() && spent.elapsed() < kStepBudgetMs) {
        const qsizetype stop = pieceEnd(m_pending, m_pendingAt);
        end.movePosition(QTextCursor::End);
        end.insertText(m_pending.mid(m_pendingAt, stop - m_pendingAt));
        m_pendingAt = stop;
    }
    if (m_pendingAt >= m_pending.size())
        finishLoad();
}

void TextViewport::finishLoad()
{
    delete m_loadTimer;
    m_loadTimer = nullptr;
    m_pending.clear();
    m_pendingAt = 0;
    if (auto *edit = qobject_cast<QQuickTextEdit *>(m_text.data()))
        if (QTextDocument *doc = edit->textDocument()->textDocument())
            doc->setUndoRedoEnabled(true);
    emit loadingChanged();
    emit loaded();
}

void TextViewport::setFlickable(QQuickItem *flickable)
{
    if (flickable == m_flickable)
        return;
    for (const auto &c : {m_x, m_y, m_w, m_h})
        disconnect(c);
    m_flickable = flickable;
    if (m_flickable) {
        // Flickable's properties, by name: its class is private.
        m_x = connect(m_flickable, SIGNAL(contentXChanged()), this, SLOT(refresh()));
        m_y = connect(m_flickable, SIGNAL(contentYChanged()), this, SLOT(refresh()));
        m_w = connect(m_flickable, &QQuickItem::widthChanged, this, &TextViewport::refresh);
        m_h = connect(m_flickable, &QQuickItem::heightChanged, this, &TextViewport::refresh);
    }
    emit changed();
}

void TextViewport::refresh()
{
    if (auto *edit = qobject_cast<QQuickTextEdit *>(m_text.data())) {
        QQuickTextEditPrivate *d = QQuickTextEditPrivate::get(edit);
        const auto before = std::exchange(d->updateType, QQuickTextEditPrivate::UpdateNone);
        d->transformChanged(edit);
        if (d->updateType != QQuickTextEditPrivate::UpdateNone)
            redraw(); // the view left what is drawn
        else
            d->updateType = before;
    }
    updateLines();
}

} // namespace skyrix::qml
