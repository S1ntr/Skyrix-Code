#include "app/AttachmentsController.h"

#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QMimeData>
#include <QThreadPool>
#include <QUrl>

#include "core/Attachments.h"

namespace skyrix {

namespace {

QString localPath(const QVariant &v)
{
    const QUrl url = v.toUrl();
    if (url.isLocalFile())
        return QDir::cleanPath(url.toLocalFile());
    const QString s = v.toString();
    if (s.startsWith(QLatin1String("file:")))
        return QDir::cleanPath(QUrl(s).toLocalFile());
    return s.isEmpty() ? s : QDir::cleanPath(s);
}

} // namespace

AttachmentsController::AttachmentsController(QString storeDir, QObject *parent)
    : QObject(parent), m_dir(std::move(storeDir))
{
}

int AttachmentsController::run(std::function<void(QVariantList &, QStringList &)> work)
{
    const int ticket = m_next++;
    QThreadPool::globalInstance()->start([this, ticket, work = std::move(work)] {
        QVariantList items;
        QStringList errors;
        work(items, errors);
        // The controller lives as long as the app.
        QMetaObject::invokeMethod(
            this,
            [this, ticket, items, errors] {
                if (!items.isEmpty())
                    emit prepared(ticket, items);
                if (!errors.isEmpty())
                    emit failed(ticket, errors);
            },
            Qt::QueuedConnection);
    });
    return ticket;
}

int AttachmentsController::add(const QVariantList &urls)
{
    QStringList paths;
    for (const QVariant &u : urls)
        if (const QString p = localPath(u); !p.isEmpty())
            paths << p;
    const QString dir = m_dir;
    return run([paths, dir](QVariantList &items, QStringList &errors) {
        for (const QString &p : paths) {
            const Attachment a = prepareAttachment(p, dir);
            if (a.error.isEmpty())
                items << attachmentToVariant(a);
            else
                errors << a.error;
        }
    });
}

void AttachmentsController::copyImage(const QVariant &source)
{
    const QString path = localPath(source);
    if (path.isEmpty()) {
        emit imageCopied(false);
        return;
    }
    QThreadPool::globalInstance()->start([this, path] {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const QImage image = reader.read();
        QMetaObject::invokeMethod(
            this,
            [this, image] {
                if (!image.isNull())
                    QGuiApplication::clipboard()->setImage(image);
                emit imageCopied(!image.isNull());
            },
            Qt::QueuedConnection);
    });
}

bool AttachmentsController::clipboardHasImage() const
{
    const QMimeData *m = QGuiApplication::clipboard()->mimeData();
    return m && m->hasImage() && !m->hasUrls();
}

QVariantList AttachmentsController::clipboardFiles() const
{
    QVariantList out;
    const QMimeData *m = QGuiApplication::clipboard()->mimeData();
    if (m && m->hasUrls())
        for (const QUrl &u : m->urls())
            if (u.isLocalFile())
                out << u;
    return out;
}

int AttachmentsController::pasteImage()
{
    const QMimeData *m = QGuiApplication::clipboard()->mimeData();
    if (!m || !m->hasImage())
        return -1;
    const QImage image = qvariant_cast<QImage>(m->imageData());
    if (image.isNull())
        return -1;
    const QString dir = m_dir;
    return run([image, dir](QVariantList &items, QStringList &errors) {
        const Attachment a = prepareImage(image, QObject::tr("Pasted image"), dir);
        if (a.error.isEmpty())
            items << attachmentToVariant(a);
        else
            errors << a.error;
    });
}

int AttachmentsController::addPickedElement(const QVariant &image, const QRectF &elementRect,
                                            const QSizeF &viewport, const QColor &color,
                                            const QString &name)
{
    const QImage shot = qvariant_cast<QImage>(image);
    if (shot.isNull())
        return -1;
    const QString dir = m_dir;
    return run(
        [shot, elementRect, viewport, color, name, dir](QVariantList &items, QStringList &errors) {
            const Attachment a =
                prepareImage(outlineElement(shot, elementRect, viewport, color), name, dir);
            if (a.error.isEmpty())
                items << attachmentToVariant(a);
            else
                errors << a.error;
        });
}

bool AttachmentsController::looksLikeImage(const QString &path)
{
    static const QList<QByteArray> formats = QImageReader::supportedImageFormats();
    const QByteArray suffix = QFileInfo(path).suffix().toLower().toLatin1();
    return !suffix.isEmpty() && suffix != "svg" && formats.contains(suffix);
}

QVariantMap AttachmentsController::sort(const QVariantList &urls, const QString &projectRoot) const
{
    QVariantList mentions;
    QVariantList attach;
    const QString root = projectRoot.isEmpty() ? QString() : QDir::cleanPath(projectRoot);
    for (const QVariant &u : urls) {
        const QString p = localPath(u);
        if (p.isEmpty())
            continue;
        const bool inside = !root.isEmpty() && (p.compare(root, Qt::CaseInsensitive) == 0 ||
                                                p.startsWith(root + QLatin1Char('/'),
#ifdef Q_OS_WIN
                                                             Qt::CaseInsensitive
#else
                                                             Qt::CaseSensitive
#endif
                                                             ));
        if (inside && !looksLikeImage(p) && p.size() > root.size()) {
            mentions << QVariantMap{{"path", p.mid(root.size() + 1)},
                                    {"isDir", QFileInfo(p).isDir()}};
        } else {
            attach << p;
        }
    }
    return {{"mentions", mentions}, {"attach", attach}};
}

} // namespace skyrix
