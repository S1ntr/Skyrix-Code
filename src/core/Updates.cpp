#include "core/Updates.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include <algorithm>

namespace skyrix::updates {

namespace {

QString bare(const QString &v)
{
    QString s = v.trimmed();
    if (s.startsWith(QLatin1Char('v')) || s.startsWith(QLatin1Char('V')))
        s.remove(0, 1);
    return s.section(QLatin1Char('+'), 0, 0); // build metadata does not order
}

int compareIdentifiers(const QString &a, const QString &b)
{
    bool an = false, bn = false;
    const qlonglong ai = a.toLongLong(&an), bi = b.toLongLong(&bn);
    if (an && bn)
        return ai < bi ? -1 : ai > bi ? 1 : 0;
    if (an != bn)
        return an ? -1 : 1; // numbers order before words
    return QString::compare(a, b, Qt::CaseInsensitive);
}

} // namespace

int compare(const QString &aIn, const QString &bIn)
{
    const QString a = bare(aIn), b = bare(bIn);
    const QString aCore = a.section(QLatin1Char('-'), 0, 0),
                  bCore = b.section(QLatin1Char('-'), 0, 0);
    const QStringList ap = aCore.split(QLatin1Char('.')), bp = bCore.split(QLatin1Char('.'));
    // As many numbers as there are: a patch of a release has four (0.1.6.1).
    for (int i = 0; i < std::max(ap.size(), bp.size()); ++i) {
        const int x = i < ap.size() ? ap[i].toInt() : 0, y = i < bp.size() ? bp[i].toInt() : 0;
        if (x != y)
            return x < y ? -1 : 1;
    }
    const QString aPre = a.section(QLatin1Char('-'), 1), bPre = b.section(QLatin1Char('-'), 1);
    if (aPre.isEmpty() || bPre.isEmpty()) // a release orders after its pre-releases
        return aPre.isEmpty() == bPre.isEmpty() ? 0 : aPre.isEmpty() ? 1 : -1;
    const QStringList ai = aPre.split(QLatin1Char('.')), bi = bPre.split(QLatin1Char('.'));
    for (int i = 0; i < std::min(ai.size(), bi.size()); ++i)
        if (const int c = compareIdentifiers(ai[i], bi[i]); c != 0)
            return c;
    return ai.size() == bi.size() ? 0 : ai.size() < bi.size() ? -1 : 1;
}

QList<Release> parse(const QByteArray &json)
{
    QList<Release> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = v.toObject();
        if (o.value("draft").toBool())
            continue;
        Release r;
        r.tag = o.value("tag_name").toString();
        r.version = bare(r.tag);
        r.name = o.value("name").toString();
        if (r.name.isEmpty())
            r.name = r.tag;
        r.notes = o.value("body").toString();
        r.published = QDateTime::fromString(o.value("published_at").toString(), Qt::ISODate);
        // A pre-release suffix makes it a beta even when the flag was forgotten.
        r.prerelease = o.value("prerelease").toBool() || r.version.contains(QLatin1Char('-'));
        r.page = o.value("html_url").toString();
        for (const QJsonValue &a : o.value("assets").toArray()) {
            const QJsonObject ao = a.toObject();
            r.assets.append({ao.value("name").toString(),
                             ao.value("browser_download_url").toString(),
                             ao.value("size").toInteger()});
        }
        if (!r.version.isEmpty())
            out.append(r);
    }
    std::sort(out.begin(), out.end(),
              [](const Release &x, const Release &y) { return compare(x.version, y.version) > 0; });
    return out;
}

const Release *newest(const QList<Release> &all, const QString &channel, const QString &current)
{
    const bool beta = channel == QLatin1String("beta");
    for (const Release &r : all) // newest first
        if ((beta || !r.prerelease) && compare(r.version, current) > 0)
            return &r;
    return nullptr;
}

ReleaseAsset assetFor(const Release &r, QString os)
{
    if (os.isEmpty()) {
#if defined(Q_OS_WIN)
        os = QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
        os = QStringLiteral("macos");
#else
        os = QStringLiteral("linux");
#endif
    }
    for (const ReleaseAsset &a : r.assets) {
        const QString n = a.name.toLower();
        if ((os == QLatin1String("windows") && n.endsWith(QLatin1String(".exe"))) ||
            (os == QLatin1String("macos") && n.endsWith(QLatin1String(".dmg"))) ||
            (os == QLatin1String("linux") && n.endsWith(QLatin1String(".appimage"))))
            return a;
    }
    return {};
}

} // namespace skyrix::updates
