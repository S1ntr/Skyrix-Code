#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

namespace skyrix::qml {

// QML: a monochrome SVG icon rasterized for crisp edges.
//   SvgIcon { source: "qrc:/…/plus.svg"; color: Theme.textMuted }
// Stroke icons on a 24-unit grid put their centre lines on whole units; at even pixel
// sizes that lands between two pixels and every such line turns into a 2-pixel blur.
// The renderer shifts by half a device pixel so those lines fill one pixel, and the
// result is drawn without filtering (no blur from a half-pixel item position either).
class SvgIcon : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QUrl source READ source WRITE setSource NOTIFY changed)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY changed)

public:
    explicit SvgIcon(QQuickItem *parent = nullptr);

    QUrl source() const { return m_source; }
    void setSource(const QUrl &source);
    QColor color() const { return m_color; }
    void setColor(const QColor &color);

    void paint(QPainter *painter) override;

    // The rasterized, tinted icon (cached); public for tests.
    static QImage render(const QString &file, int pixels, const QColor &color);

signals:
    void changed();

private:
    QUrl m_source;
    QColor m_color{Qt::black};
};

} // namespace skyrix::qml
