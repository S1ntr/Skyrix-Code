#include "core/Attachments.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QPainter>
#include <QStringDecoder>

#include <algorithm>
#include <cmath>

namespace skyrix {

namespace {

QString hashName(const QByteArray &bytes)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex().left(16));
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (QFileInfo::exists(path) && QFileInfo(path).size() == bytes.size())
        return true; // the same content was attached before
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(bytes) == bytes.size();
}

QByteArray encode(const QImage &image, const char *format, int quality = -1)
{
    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    image.save(&buf, format, quality);
    return out;
}

} // namespace

QImage outlineElement(const QImage &shot, const QRectF &elementRect, const QSizeF &viewport,
                      const QColor &color)
{
    if (shot.isNull() || viewport.width() <= 0 || viewport.height() <= 0 ||
        elementRect.width() <= 0 || elementRect.height() <= 0)
        return shot;
    const qreal sx = shot.width() / viewport.width();
    const qreal sy = shot.height() / viewport.height();
    const QRectF bounds(0, 0, shot.width(), shot.height());
    const QRectF element(elementRect.x() * sx, elementRect.y() * sy, elementRect.width() * sx,
                         elementRect.height() * sy);
    if (!element.intersects(bounds))
        return shot;
    // The same weight on a small and a big (HiDPI) picture.
    const qreal line =
        std::clamp(std::round(std::min(shot.width(), shot.height()) / 240.0), 3.0, 8.0);
    const qreal gap = line; // between the element's edge and the line
    const QRectF ring =
        element.adjusted(-gap - line / 2, -gap - line / 2, gap + line / 2, gap + line / 2)
            .intersected(bounds.adjusted(line, line, -line, -line));
    if (ring.isEmpty())
        return shot;
    QImage out = shot.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    // Painted in the picture's own pixels: a HiDPI grab carries its screen's ratio, which
    // would make QPainter work in logical units.
    out.setDevicePixelRatio(1);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(Qt::NoBrush);
    const qreal radius = line * 1.5;
    // A light halo under the line: it stays visible on dark pages and on the accent itself.
    QColor halo(Qt::white);
    halo.setAlphaF(0.85);
    p.setPen(QPen(halo, line * 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawRoundedRect(ring, radius, radius);
    p.setPen(QPen(color, line, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawRoundedRect(ring, radius, radius);
    p.end();
    return out;
}

Attachment prepareImage(const QImage &source, const QString &name, const QString &storeDir,
                        const AttachmentLimits &limits)
{
    Attachment a;
    a.kind = QStringLiteral("image");
    a.name = name.isEmpty() ? QStringLiteral("image.png") : name;
    if (source.isNull()) {
        a.error = QObject::tr("The picture could not be read.");
        return a;
    }
    QImage img = source;
    if (std::max(img.width(), img.height()) > limits.maxEdge)
        img = img.scaled(limits.maxEdge, limits.maxEdge, Qt::KeepAspectRatio,
                         Qt::SmoothTransformation);
    QByteArray bytes = encode(img, "PNG");
    QString ext = QStringLiteral("png");
    a.mediaType = QStringLiteral("image/png");
    if (bytes.size() > limits.maxImageBytes) {
        // A photo: JPEG, on white where it was transparent; smaller until it fits.
        QImage flat(img.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        {
            QPainter p(&flat);
            p.drawImage(0, 0, img);
        }
        int quality = 85;
        bytes = encode(flat, "JPEG", quality);
        while (bytes.size() > limits.maxImageBytes && flat.width() > 64) {
            if (quality > 60)
                quality -= 15;
            else
                flat = flat.scaled(flat.width() * 3 / 4, flat.height() * 3 / 4, Qt::KeepAspectRatio,
                                   Qt::SmoothTransformation);
            bytes = encode(flat, "JPEG", quality);
        }
        img = std::move(flat);
        ext = QStringLiteral("jpg");
        a.mediaType = QStringLiteral("image/jpeg");
    }
    a.width = img.width();
    a.height = img.height();
    a.bytes = bytes.size();
    a.path = QDir(storeDir).filePath(hashName(bytes) + QLatin1Char('.') + ext);
    if (bytes.isEmpty() || !writeFile(a.path, bytes))
        a.error = QObject::tr("The picture could not be saved.");
    return a;
}

Attachment prepareAttachment(const QString &sourcePath, const QString &storeDir,
                             const AttachmentLimits &limits)
{
    Attachment a;
    const QFileInfo info(sourcePath);
    a.name = info.fileName();
    if (!info.isFile()) {
        a.error = info.isDir() ? QObject::tr("%1 is a folder.").arg(a.name)
                               : QObject::tr("%1 was not found.").arg(a.name);
        return a;
    }

    QImageReader reader(sourcePath);
    reader.setAutoTransform(true);
    const QByteArray format = reader.format().toLower();
    if (!format.isEmpty() && reader.canRead() && format != "svg" && format != "pdf") {
        // Formats the APIs take as they are, when small enough: kept byte for byte
        // (an animated GIF stays animated).
        static const QList<QByteArray> direct = {"png", "jpeg", "jpg", "gif", "webp"};
        const QSize size = reader.size();
        if (direct.contains(format) && info.size() <= limits.maxImageBytes && size.isValid() &&
            std::max(size.width(), size.height()) <= limits.maxEdge) {
            QFile f(sourcePath);
            if (f.open(QIODevice::ReadOnly)) {
                const QByteArray bytes = f.readAll();
                const QString ext =
                    format == "jpg" ? QStringLiteral("jpeg") : QString::fromLatin1(format);
                a.kind = QStringLiteral("image");
                a.mediaType = QStringLiteral("image/") + ext;
                a.width = size.width();
                a.height = size.height();
                a.bytes = bytes.size();
                a.path = QDir(storeDir).filePath(hashName(bytes) + QLatin1Char('.') + ext);
                if (!writeFile(a.path, bytes))
                    a.error = QObject::tr("The picture could not be saved.");
                return a;
            }
        }
        const Attachment img = prepareImage(reader.read(), a.name, storeDir, limits);
        return img;
    }

    // Anything else must be text.
    a.kind = QStringLiteral("file");
    a.mediaType = QStringLiteral("text/plain");
    if (info.size() > limits.maxFileBytes) {
        a.error =
            QObject::tr("%1 is too large to attach (%2 KB at most). Mention it with @ instead.")
                .arg(a.name)
                .arg(limits.maxFileBytes / 1024);
        return a;
    }
    QFile f(sourcePath);
    if (!f.open(QIODevice::ReadOnly)) {
        a.error = QObject::tr("%1 could not be read.").arg(a.name);
        return a;
    }
    const QByteArray bytes = f.readAll();
    QStringDecoder utf8(QStringDecoder::Utf8);
    (void)utf8.decode(bytes); // only whether it is valid UTF-8
    if (utf8.hasError() || bytes.contains('\0')) {
        a.error = QObject::tr("%1 is neither text nor a picture.").arg(a.name);
        return a;
    }
    a.bytes = bytes.size();
    a.path = QDir(storeDir).filePath(hashName(bytes) + QLatin1Char('/') + a.name);
    if (!writeFile(a.path, bytes))
        a.error = QObject::tr("%1 could not be saved.").arg(a.name);
    return a;
}

QJsonObject attachmentBlock(const Attachment &a)
{
    QFile f(a.path);
    if (a.path.isEmpty() || !f.exists())
        return {};
    // "path<TAB>lines<TAB>kind<TAB>note<TAB>name", as the transcript reads mention chips.
    // Kinds: "image", "attachment" (a file's copy; "file" is an @mention of the project).
    const QString chip =
        a.path + QStringLiteral("\t\t") +
        (a.kind == QLatin1String("image") ? a.kind : QStringLiteral("attachment")) +
        QStringLiteral("\t\t") + a.name;
    // A picture by reference: the data goes in when a request is built (inlineImages),
    // so storing, reopening and estimating never carry megabytes of base64.
    if (a.kind == QLatin1String("image"))
        return {
            {"type", "image"},
            {"source", QJsonObject{{"type", "base64"}, {"media_type", a.mediaType}, {"data", ""}}},
            {"skyrix_file", a.path},
            {"skyrix_mention", chip}};
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = f.readAll();
    QString name = a.name;
    name.replace(QLatin1Char('"'), QLatin1Char('\''));
    return {{"type", "text"},
            {"text",
             QStringLiteral("<file name=\"%1\">\n%2\n</file>").arg(name, QString::fromUtf8(bytes))},
            {"skyrix_mention", chip}};
}

QVariantMap attachmentToVariant(const Attachment &a)
{
    return {{"path", a.path},   {"name", a.name},     {"kind", a.kind},  {"mediaType", a.mediaType},
            {"width", a.width}, {"height", a.height}, {"bytes", a.bytes}};
}

Attachment attachmentFromVariant(const QVariantMap &m)
{
    Attachment a;
    a.path = m.value("path").toString();
    a.name = m.value("name").toString();
    a.kind = m.value("kind").toString();
    a.mediaType = m.value("mediaType").toString();
    a.width = m.value("width").toInt();
    a.height = m.value("height").toInt();
    a.bytes = m.value("bytes").toLongLong();
    return a;
}

QVariantList attachmentsOfMessage(const QJsonArray &content)
{
    QVariantList out;
    for (const auto &v : content) {
        const QJsonObject b = v.toObject();
        // "path<TAB>lines<TAB>kind<TAB>note<TAB>name" (attachmentBlock)
        const QStringList chip = b.value("skyrix_mention").toString().split(QLatin1Char('\t'));
        if (chip.size() < 5)
            continue;
        const bool image = chip[2] == QLatin1String("image");
        if (!image && chip[2] != QLatin1String("attachment"))
            continue; // an @mention of a project file
        const QFileInfo fi(chip[0]);
        if (!fi.isFile())
            continue;
        Attachment a;
        a.path = chip[0];
        a.name = chip[4].isEmpty() ? fi.fileName() : chip[4];
        a.kind = image ? QStringLiteral("image") : QStringLiteral("file");
        a.mediaType = image ? b.value("source").toObject().value("media_type").toString()
                            : QStringLiteral("text/plain");
        a.bytes = fi.size();
        if (image) {
            const QSize size = QImageReader(a.path).size();
            a.width = size.width();
            a.height = size.height();
        }
        out.append(attachmentToVariant(a));
    }
    return out;
}

QJsonObject inlineImage(const QJsonObject &block)
{
    const QString path = block.value("skyrix_file").toString();
    QJsonObject source = block.value("source").toObject();
    if (path.isEmpty() || !source.value("data").toString().isEmpty())
        return block;
    // The same pictures go out with every request of a session: kept encoded (bounded).
    static QHash<QString, QString> cache;
    static qsizetype cached = 0;
    QString data = cache.value(path);
    if (data.isEmpty()) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return {{"type", "text"},
                    {"text", QObject::tr("[A picture that is no longer available: %1]")
                                 .arg(QFileInfo(path).fileName())}};
        data = QString::fromLatin1(f.readAll().toBase64());
        if (cached + data.size() > qsizetype(96) * 1024 * 1024) {
            cache.clear();
            cached = 0;
        }
        cache.insert(path, data);
        cached += data.size();
    }
    QJsonObject out = block;
    source.insert("data", data);
    out.insert("source", source);
    return out;
}

QJsonArray withoutPictures(const QJsonArray &messages, int *replaced)
{
    int n = 0;
    QJsonArray out;
    for (const auto &mv : messages) {
        QJsonObject m = mv.toObject();
        QJsonArray content;
        for (const auto &bv : m.value("content").toArray()) {
            const QJsonObject b = bv.toObject();
            if (b.value("type").toString() == QLatin1String("tool_result")) {
                content.append(mapPictures(b, [&n](const QJsonObject &) {
                    ++n;
                    return QJsonObject{
                        {"type", "text"},
                        {"text",
                         QObject::tr("[The tool returned a picture; this model cannot see it.]")}};
                }));
                continue;
            }
            if (b.value("type").toString() != QLatin1String("image")) {
                content.append(b);
                continue;
            }
            ++n;
            // (Request history: the Skyrix keys with the picture's name are gone already.)
            content.append(QJsonObject{
                {"type", "text"},
                {"text",
                 QObject::tr("[The user attached a picture; this model cannot see pictures.]")}});
        }
        if (m.value("content").isArray())
            m.insert("content", content);
        out.append(m);
    }
    if (replaced)
        *replaced = n;
    return out;
}

QJsonObject toolImageBlock(const Attachment &a)
{
    return {{"type", "image"},
            {"source", QJsonObject{{"type", "base64"}, {"media_type", a.mediaType}, {"data", ""}}},
            {"skyrix_file", a.path}};
}

QJsonObject mapPictures(const QJsonObject &block,
                        const std::function<QJsonObject(const QJsonObject &)> &fn)
{
    const QString type = block.value("type").toString();
    if (type == QLatin1String("image"))
        return fn(block);
    if (type != QLatin1String("tool_result") || !block.value("content").isArray())
        return block;
    QJsonArray content;
    for (const auto &v : block.value("content").toArray()) {
        const QJsonObject o = v.toObject();
        content.append(o.value("type").toString() == QLatin1String("image") ? fn(o) : o);
    }
    QJsonObject out = block;
    out.insert("content", content);
    return out;
}

QString toolResultText(const QJsonValue &content)
{
    if (!content.isArray())
        return content.toString();
    QStringList parts;
    for (const auto &v : content.toArray()) {
        const QJsonObject o = v.toObject();
        if (o.value("type").toString() == QLatin1String("text"))
            parts << o.value("text").toString();
    }
    return parts.join(QStringLiteral("\n\n"));
}

} // namespace skyrix
