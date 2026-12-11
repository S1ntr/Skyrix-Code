#include "ui/SvgIcon.h"

#include <QCache>
#include <QPainter>
#include <QQuickWindow>
#include <QSvgRenderer>

#include <cmath>

namespace skyrix::qml {

namespace {
QString fileOf(const QUrl &url)
{
    if (url.scheme() == QLatin1String("qrc"))
        return QLatin1Char(':') + url.path();
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}
} // namespace

SvgIcon::SvgIcon(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    // Whole pixels, no filtering: the texture is exactly the item's pixel size.
    setAntialiasing(false);
    setSmooth(false);
    connect(this, &QQuickItem::widthChanged, this, [this] { update(); });
    connect(this, &QQuickItem::heightChanged, this, [this] { update(); });
}

void SvgIcon::setSource(const QUrl &source)
{
    if (source == m_source)
        return;
    m_source = source;
    emit changed();
    update();
}

void SvgIcon::setColor(const QColor &color)
{
    if (color == m_color)
        return;
    m_color = color;
    emit changed();
    update();
}

QImage SvgIcon::render(const QString &file, int pixels, const QColor &color)
{
    static QCache<QString, QImage> cache(400);
    const QString key = file + QLatin1Char('|') + QString::number(pixels) + QLatin1Char('|') +
                        QString::number(color.rgba(), 16);
    if (const QImage *hit = cache.object(key))
        return *hit;

    QImage img(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QSvgRenderer svg(file);
    if (svg.isValid()) {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        // Centre lines of a 24-grid icon fall on pixel edges at even sizes: half a pixel
        // puts them on pixel centres (one solid pixel instead of two grey ones).
        // A transparent colour keeps the SVG's own colours (brand logos): no tint, no shift.
        const bool tint = color.alpha() > 0;
        const qreal shift = tint && pixels % 2 == 0 ? 0.5 : 0.0;
        svg.render(&p, QRectF(shift, shift, pixels, pixels));
        if (tint) {
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(img.rect(), color);
        }
    }
    cache.insert(key, new QImage(img));
    return img;
}

void SvgIcon::paint(QPainter *painter)
{
    if (m_source.isEmpty() || width() <= 0)
        return;
    const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const int pixels = int(std::lround(std::min(width(), height()) * dpr));
    QImage img = render(fileOf(m_source), pixels, m_color);
    img.setDevicePixelRatio(dpr);
    const qreal side = pixels / dpr;
    painter->drawImage(QPointF((width() - side) / 2, (height() - side) / 2), img);
}

} // namespace skyrix::qml
