#pragma once

#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

#include <functional>

namespace skyrix {

// A file or picture the user attached to a message. It is copied into the app's
// attachment folder first (pictures scaled to what models take), so the message
// never depends on the original staying where it was.
struct Attachment {
    QString path;      // the stored copy (absolute)
    QString name;      // shown to the user, e.g. "screenshot.png"
    QString kind;      // "image" | "file"
    QString mediaType; // image/png, image/jpeg, … ; text/plain for files
    int width = 0, height = 0;
    qint64 bytes = 0;
    QString error; // could not be attached (why)
};

struct AttachmentLimits {
    int maxEdge = 1568;                         // longest side models use without scaling again
    qint64 maxImageBytes = qint64(3700) * 1024; // under the 5 MB base64 cap of the APIs
    qint64 maxFileBytes = qint64(256) * 1024;   // text files
};

// Both run off the UI thread (decoding and scaling a big picture takes a while).
Attachment prepareAttachment(const QString &sourcePath, const QString &storeDir,
                             const AttachmentLimits &limits = {});
Attachment prepareImage(const QImage &image, const QString &name, const QString &storeDir,
                        const AttachmentLimits &limits = {});

// A picture of a page's visible part with an outline drawn around one element, for the
// browser's element picker. `elementRect` and `viewport` are in the page's CSS pixels (the
// element's client rect and the window's inner size, taken together), so the outline sits
// right whatever the scroll position, zoom and screen scale. The outline lies just outside
// the element (its edges stay visible) and is kept inside the picture when the element is
// larger than the visible part. `shot` comes back unchanged when the element is not on it.
QImage outlineElement(const QImage &shot, const QRectF &elementRect, const QSizeF &viewport,
                      const QColor &color);

// The message content block for a prepared attachment: an image block
// ({type: image, source: {base64}}, the data added by inlineImage) or the file's text (<file
// name="…">…</file>). Carries "skyrix_mention" for the transcript chip
// ("path\t\timage|attachment\t"). Empty when the stored copy is gone.
QJsonObject attachmentBlock(const Attachment &a);

// An image block stored by reference ("skyrix_file") with its base64 data filled in,
// for a request; a text note when the file is gone. Other blocks come back as they are.
// UI thread only (a small cache).
QJsonObject inlineImage(const QJsonObject &block);

// The history for a model that cannot see pictures: each picture becomes a short text
// note (pictures in tool results too). `replaced` counts them.
QJsonArray withoutPictures(const QJsonArray &messages, int *replaced = nullptr);

// A picture a tool returned (stored by prepareImage), as the tool result carries it: an image
// block by reference, like attachmentBlock() but without the transcript chip.
QJsonObject toolImageBlock(const Attachment &a);

// `block` with `fn` applied to its pictures: the block itself when it is an image, the image
// blocks inside a tool_result's content otherwise. Other blocks come back as they are.
QJsonObject mapPictures(const QJsonObject &block,
                        const std::function<QJsonObject(const QJsonObject &)> &fn);

// The text of a tool_result's content: a string, or the text blocks of an array.
QString toolResultText(const QJsonValue &content);

// As QML and the message queue carry it: {path, name, kind, mediaType, width, height, bytes}.
QVariantMap attachmentToVariant(const Attachment &a);
Attachment attachmentFromVariant(const QVariantMap &m);

// The attachments of a stored user message (its attachmentBlock()s), as attachmentToVariant()
// gives them, for putting the message back into the composer. Copies that are gone are left out;
// @mentions of project files are not attachments.
QVariantList attachmentsOfMessage(const QJsonArray &content);

// Rough token cost of an image block for context estimates (the API counts about
// width*height/750; a model-sized picture is ~1.6k).
constexpr qint64 kImageTokenEstimate = 1600;

} // namespace skyrix
