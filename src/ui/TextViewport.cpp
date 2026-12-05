#include "ui/TextViewport.h"

#include <QAbstractTextDocumentLayout>
#include <QQuickTextDocument>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
#include <QtQuick/private/qquicktextedit_p_p.h>

#include <algorithm>

namespace skyrix::qml {

void TextViewport::setText(QQuickItem *text)
{
    if (text == m_text)
        return;
    disconnect(m_doc);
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
        updateLines();
    });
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
    if (auto *edit = qobject_cast<QQuickTextEdit *>(m_text.data()))
        QQuickTextEditPrivate::get(edit)->transformChanged(edit);
    updateLines();
}

} // namespace skyrix::qml
