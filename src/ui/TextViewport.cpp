#include "ui/TextViewport.h"

#include <QtQuick/private/qquicktextedit_p_p.h>

namespace skyrix::qml {

void TextViewport::setText(QQuickItem *text)
{
    if (text == m_text)
        return;
    m_text = text;
    emit changed();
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
}

} // namespace skyrix::qml
