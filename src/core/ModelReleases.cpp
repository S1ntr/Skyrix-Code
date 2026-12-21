#include "core/ModelReleases.h"

#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace skyrix::modelreleases {

namespace {

const QStringList &families()
{
    static const QStringList f{QStringLiteral("fable"), QStringLiteral("opus"),
                               QStringLiteral("sonnet"), QStringLiteral("haiku")};
    return f;
}

QString nameOf(const QString &family, int version)
{
    QString n = family.left(1).toUpper() + family.mid(1) + QLatin1Char(' ') +
                QString::number(version / 1000);
    if (version % 1000)
        n += QLatin1Char('.') + QString::number(version % 1000);
    return n;
}

// "Opus 5.5" -> ("opus", 5005); a name without a family or number -> false.
bool parseName(const QString &name, QString *family, int *version)
{
    static const QRegularExpression re(QStringLiteral("^(\\w+)\\s+(\\d+)(?:\\.(\\d+))?"));
    const auto m = re.match(name.trimmed());
    if (!m.hasMatch())
        return false;
    const QString f = m.captured(1).toLower();
    if (!families().contains(f))
        return false;
    *family = f;
    *version = m.captured(2).toInt() * 1000 + m.captured(3).toInt();
    return true;
}

} // namespace

bool parseId(const QString &id, QString *family, int *version)
{
    // The minor part has one or two digits: "claude-opus-4-5-20251101" is a dated snapshot.
    static const QRegularExpression re(
        QStringLiteral("^claude-(fable|opus|sonnet|haiku)-(\\d+)(?:-(\\d{1,2}))?$"));
    const auto m = re.match(id);
    if (!m.hasMatch())
        return false;
    if (family)
        *family = m.captured(1);
    if (version)
        *version = m.captured(2).toInt() * 1000 + m.captured(3).toInt();
    return true;
}

QList<ReleasedModel> parseClaude(const QByteArray &catalogJson)
{
    QList<ReleasedModel> out;
    const QJsonObject models = QJsonDocument::fromJson(catalogJson)
                                   .object()
                                   .value(QLatin1String("anthropic"))
                                   .toObject()
                                   .value(QLatin1String("models"))
                                   .toObject();
    for (auto it = models.begin(); it != models.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        const QString id = o.value(QLatin1String("id")).toString(it.key());
        ReleasedModel m;
        if (!parseId(id, &m.family, &m.version))
            continue;
        m.id = id;
        m.name = nameOf(m.family, m.version);
        m.released =
            QDate::fromString(o.value(QLatin1String("release_date")).toString(), Qt::ISODate);
        const QJsonObject limit = o.value(QLatin1String("limit")).toObject();
        m.contextWindow = qint64(limit.value(QLatin1String("context")).toDouble());
        m.maxOutputTokens = qint64(limit.value(QLatin1String("output")).toDouble());
        out.append(m);
    }
    std::sort(out.begin(), out.end(), [](const ReleasedModel &a, const ReleasedModel &b) {
        return a.version != b.version ? a.version > b.version : a.family < b.family;
    });
    return out;
}

QJsonArray newerThanCli(const QJsonArray &reported, const QList<ReleasedModel> &released)
{
    // The CLI's newest model per family, and every id it already offers.
    QHash<QString, QJsonObject> newest;
    QHash<QString, int> newestVersion;
    QSet<QString> known;
    for (const auto &v : reported) {
        const QJsonObject o = v.toObject();
        const QString value = o.value(QLatin1String("value")).toString();
        const QString resolved = o.value(QLatin1String("resolvedModel")).toString();
        known.insert(value);
        known.insert(resolved);
        QString family;
        int version = 0;
        if (!parseId(value, &family, &version) && !parseId(resolved, &family, &version) &&
            !parseName(o.value(QLatin1String("displayName")).toString(), &family, &version))
            continue;
        if (version > newestVersion.value(family, -1)) {
            newestVersion.insert(family, version);
            newest.insert(family, o);
        }
    }
    QJsonArray out;
    QSet<QString> added; // "opus 6000": one model the catalog lists twice ("-6", "-6-0")
    for (const ReleasedModel &m : released) {
        if (known.contains(m.id) || !newestVersion.contains(m.family) ||
            m.version <= newestVersion.value(m.family))
            continue;
        const QString key = m.family + QLatin1Char(' ') + QString::number(m.version);
        if (added.contains(key))
            continue;
        added.insert(key);
        // What the family's newest model can do (effort, thinking, fast mode), its own name.
        QJsonObject entry = newest.value(m.family);
        entry.remove(QLatin1String("description"));
        entry.insert(QLatin1String("value"), m.id);
        entry.insert(QLatin1String("resolvedModel"), m.id);
        entry.insert(QLatin1String("displayName"), m.name);
        out.append(entry);
    }
    return out;
}

} // namespace skyrix::modelreleases
