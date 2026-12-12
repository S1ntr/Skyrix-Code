#pragma once

#include <QColor>
#include <QObject>
#include <QRectF>
#include <QSizeF>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

#include <functional>

namespace skyrix {

// QML `Attachments`: turns dropped, picked or pasted files and pictures into attachments
// for the composer. The work (reading, decoding, scaling, copying) runs off the UI thread;
// `prepared` / `failed` answer the ticket a call returned.
class AttachmentsController : public QObject {
    Q_OBJECT
public:
    explicit AttachmentsController(QString storeDir, QObject *parent = nullptr);

    // urls: file URLs or local paths.
    Q_INVOKABLE int add(const QVariantList &urls);
    // The picture on the clipboard (a screenshot); -1 when there is none.
    Q_INVOKABLE int pasteImage();
    Q_INVOKABLE bool clipboardHasImage() const;
    // The browser's element picker: a picture of the page (grabToImage's image) with the
    // picked element outlined (outlineElement: rect and viewport in CSS px). -1 when the
    // picture is empty.
    Q_INVOKABLE int addPickedElement(const QVariant &image, const QRectF &elementRect,
                                     const QSizeF &viewport, const QColor &color,
                                     const QString &name);
    // Local files a file manager put on the clipboard (Copy in Explorer / Finder).
    Q_INVOKABLE QVariantList clipboardFiles() const;
    // Splits dropped or picked files: text files inside `projectRoot` become @mentions
    // (relative paths: the agent reads them where they are), everything else (pictures,
    // files from elsewhere) is attached. {mentions: [{path, isDir}], attach: [path]}.
    Q_INVOKABLE QVariantMap sort(const QVariantList &urls, const QString &projectRoot) const;

    // file:// URL of a stored attachment, for Image.source.
    Q_INVOKABLE QUrl fileUrl(const QString &path) const { return QUrl::fromLocalFile(path); }

    // Puts a picture (file URL or path) on the clipboard, as a picture other apps can paste.
    // Read off the UI thread; `imageCopied` tells how it went.
    Q_INVOKABLE void copyImage(const QVariant &source);

    static bool looksLikeImage(const QString &path);

signals:
    // items: [{path, name, kind: image | file, mediaType, width, height, bytes}]
    void prepared(int ticket, const QVariantList &items);
    void failed(int ticket, const QStringList &errors);
    void imageCopied(bool ok);

private:
    int run(std::function<void(QVariantList &, QStringList &)> work);
    QString m_dir;
    int m_next = 1;
};

} // namespace skyrix
