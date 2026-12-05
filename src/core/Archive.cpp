#include "core/Archive.h"

#include <QtEndian>

#include <zlib.h> // Qt's own copy (Qt6::ZlibPrivate) or the system's

namespace skyrix {

namespace {

// Relative, '/'-separated, no '..', no drive letters or backslashes; empty when unsafe.
QString cleanPath(const QString &raw)
{
    if (raw.isEmpty() || raw.contains(QChar(0)) || raw.startsWith(QLatin1Char('/')) ||
        raw.contains(QLatin1Char('\\')) || (raw.size() > 1 && raw.at(1) == QLatin1Char(':')))
        return {};
    QStringList kept;
    for (const QString &part : raw.split(QLatin1Char('/'))) {
        if (part == QLatin1String(".."))
            return {};
        if (!part.isEmpty() && part != QLatin1String("."))
            kept << part;
    }
    return kept.join(QLatin1Char('/'));
}

// Raw deflate (zip) or gzip (windowBits 16 + 15) into at most `maxBytes`.
bool inflateData(const QByteArray &in, int windowBits, qint64 maxBytes, QByteArray *out)
{
    z_stream zs{};
    if (inflateInit2(&zs, windowBits) != Z_OK)
        return false;
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.constData()));
    zs.avail_in = uInt(in.size());
    out->clear();
    char buf[64 * 1024];
    int rc = Z_OK;
    while (rc != Z_STREAM_END) {
        zs.next_out = reinterpret_cast<Bytef *>(buf);
        zs.avail_out = sizeof buf;
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            inflateEnd(&zs);
            return false;
        }
        const qsizetype got = qsizetype(sizeof buf - zs.avail_out);
        if (out->size() + got > maxBytes) {
            inflateEnd(&zs);
            return false;
        }
        out->append(buf, got);
        if (rc == Z_OK && zs.avail_in == 0 && got == 0) { // truncated
            inflateEnd(&zs);
            return false;
        }
    }
    inflateEnd(&zs);
    return true;
}

QString tarString(const char *p, int len)
{
    int n = 0;
    while (n < len && p[n])
        ++n;
    return QString::fromUtf8(p, n);
}

bool extractTar(const QByteArray &tar, QList<QPair<QString, QByteArray>> *files, QString *error,
                const ArchiveLimits &limits)
{
    qint64 total = 0;
    qsizetype off = 0;
    while (off + 512 <= tar.size()) {
        const char *h = tar.constData() + off;
        bool zero = true;
        for (int i = 0; i < 512 && zero; ++i)
            zero = h[i] == 0;
        if (zero)
            break;
        const QString name = tarString(h, 100);
        const QString prefix = tarString(h + 345, 155);
        bool ok = false;
        const qint64 size = tarString(h + 124, 12).trimmed().toLongLong(&ok, 8);
        if (!ok || size < 0) {
            *error = QStringLiteral("The archive is damaged.");
            return false;
        }
        const char type = h[156];
        off += 512;
        if (type == '1' || type == '2') {
            *error = QStringLiteral("The archive contains links, which skills may not.");
            return false;
        }
        if (type == 0 || type == '0') {
            if (off + size > tar.size()) {
                *error = QStringLiteral("The archive is incomplete.");
                return false;
            }
            const QString path = cleanPath(prefix.isEmpty() ? name : prefix + '/' + name);
            if (path.isEmpty()) {
                *error = QStringLiteral("The archive contains an unsafe path: %1").arg(name);
                return false;
            }
            total += size;
            if (total > limits.maxBytes || files->size() >= limits.maxFiles) {
                *error = QStringLiteral("The archive is too large.");
                return false;
            }
            files->append({path, tar.mid(off, size)});
        }
        // Directories, PAX and GNU metadata entries are skipped like the official installer.
        off += (size + 511) / 512 * 512;
    }
    return true;
}

quint16 u16(const QByteArray &d, qsizetype at)
{
    return qFromLittleEndian<quint16>(d.constData() + at);
}
quint32 u32(const QByteArray &d, qsizetype at)
{
    return qFromLittleEndian<quint32>(d.constData() + at);
}

bool extractZip(const QByteArray &zip, QList<QPair<QString, QByteArray>> *files, QString *error,
                const ArchiveLimits &limits)
{
    auto bad = [error](const QString &why) {
        *error = why;
        return false;
    };
    // End of central directory: the last 22 bytes, or earlier with an archive comment.
    qsizetype eocd = -1;
    for (qsizetype i = zip.size() - 22; i >= 0 && i >= zip.size() - 22 - 65535; --i)
        if (u32(zip, i) == 0x06054b50) {
            eocd = i;
            break;
        }
    if (eocd < 0)
        return bad(QStringLiteral("The archive is damaged."));
    const quint16 count = u16(zip, eocd + 10);
    qsizetype cd = u32(zip, eocd + 16);
    if (count == 0xffff || u32(zip, eocd + 16) == 0xffffffff)
        return bad(QStringLiteral("ZIP64 archives are not supported."));
    qint64 total = 0;
    for (int i = 0; i < count; ++i) {
        if (cd + 46 > zip.size() || u32(zip, cd) != 0x02014b50)
            return bad(QStringLiteral("The archive is damaged."));
        const quint16 method = u16(zip, cd + 10);
        const quint32 csize = u32(zip, cd + 20), usize = u32(zip, cd + 24);
        const quint16 nlen = u16(zip, cd + 28), elen = u16(zip, cd + 30), clen = u16(zip, cd + 32);
        const quint32 attrs = u32(zip, cd + 38), local = u32(zip, cd + 42);
        if (cd + 46 + nlen > zip.size())
            return bad(QStringLiteral("The archive is damaged."));
        const QString name = QString::fromUtf8(zip.constData() + cd + 46, nlen);
        cd += 46 + nlen + elen + clen;
        if (name.endsWith(QLatin1Char('/')))
            continue; // a folder
        if (((attrs >> 16) & 0xF000) == 0xA000)
            return bad(QStringLiteral("The archive contains links, which skills may not."));
        const QString path = cleanPath(name);
        if (path.isEmpty())
            return bad(QStringLiteral("The archive contains an unsafe path: %1").arg(name));
        total += usize;
        if (total > limits.maxBytes || files->size() >= limits.maxFiles)
            return bad(QStringLiteral("The archive is too large."));
        if (qsizetype(local) + 30 > zip.size() || u32(zip, local) != 0x04034b50)
            return bad(QStringLiteral("The archive is damaged."));
        const qsizetype data = local + 30 + u16(zip, local + 26) + u16(zip, local + 28);
        if (data + qsizetype(csize) > zip.size())
            return bad(QStringLiteral("The archive is incomplete."));
        const QByteArray raw = zip.mid(data, csize);
        QByteArray out;
        if (method == 0)
            out = raw;
        else if (method != 8 || !inflateData(raw, -MAX_WBITS, usize, &out))
            return bad(QStringLiteral("“%1” in the archive could not be unpacked.").arg(name));
        if (out.size() != qsizetype(usize))
            return bad(QStringLiteral("The archive is damaged."));
        files->append({path, out});
    }
    return true;
}

} // namespace

bool gunzip(const QByteArray &data, QByteArray *out, qint64 maxBytes)
{
    return inflateData(data, 16 + MAX_WBITS, maxBytes, out);
}

bool extractArchive(const QByteArray &data, QList<QPair<QString, QByteArray>> *files,
                    QString *error, ArchiveLimits limits)
{
    QString dummy;
    if (!error)
        error = &dummy;
    files->clear();
    if (data.size() >= 4 && u32(data, 0) == 0x04034b50)
        return extractZip(data, files, error, limits);
    if (data.size() >= 2 && uchar(data[0]) == 0x1f && uchar(data[1]) == 0x8b) {
        QByteArray tar;
        // Tar adds a 512-byte header per entry on top of the file bytes.
        if (!gunzip(data, &tar, limits.maxBytes + (limits.maxFiles + 4) * 512)) {
            *error = QStringLiteral("The archive could not be unpacked (damaged or too large).");
            return false;
        }
        return extractTar(tar, files, error, limits);
    }
    *error = QStringLiteral("Unknown archive format (expected .tar.gz or .zip).");
    return false;
}

} // namespace skyrix
