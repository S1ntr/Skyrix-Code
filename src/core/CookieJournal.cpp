#include "core/CookieJournal.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace skyrix {

CookieJournal::CookieJournal(const QString &file, QObject *parent) : QObject(parent), m_file(file)
{
    m_write.setSingleShot(true);
    connect(&m_write, &QTimer::timeout, this, &CookieJournal::flush);
    m_expire.setSingleShot(true);
    connect(&m_expire, &QTimer::timeout, this, &CookieJournal::flush);
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly))
        return;
    for (const auto &v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        QList<QNetworkCookie> parsed =
            QNetworkCookie::parseCookies(o.value("cookie").toString().toUtf8());
        if (parsed.isEmpty())
            continue;
        // As it was: parsing rewrites a domain (a leading dot) and drops an odd path.
        parsed.first().setDomain(o.value("domain").toString());
        parsed.first().setPath(o.value("path").toString());
        m_pending.append({parsed.first(), o.value("removed").toBool(), o.value("at").toInteger()});
    }
    // Kept until they are noted again (put back) and that is saved.
    m_changes = m_pending;
    for (Change &c : m_changes)
        c.at = QDateTime::currentMSecsSinceEpoch();
    if (!m_changes.isEmpty())
        m_expire.start(keepMs);
}

CookieJournal::~CookieJournal()
{
    if (m_write.isActive())
        flush();
}

void CookieJournal::note(const QNetworkCookie &cookie, bool removed)
{
    m_changes.removeIf([&cookie](const Change &c) { return c.cookie.hasSameIdentifier(cookie); });
    m_changes.append({cookie, removed, QDateTime::currentMSecsSinceEpoch()});
    if (!m_write.isActive()) // a page that sets many: one write
        m_write.start(writeDelayMs);
}

void CookieJournal::drop()
{
    const qint64 old = QDateTime::currentMSecsSinceEpoch() - keepMs;
    m_changes.removeIf([old](const Change &c) { return c.at <= old; });
}

void CookieJournal::flush()
{
    m_write.stop();
    drop();
    if (m_changes.isEmpty()) {
        QFile::remove(m_file);
        return;
    }
    QJsonArray out;
    for (const Change &c : std::as_const(m_changes))
        out.append(QJsonObject{{"cookie", QString::fromUtf8(c.cookie.toRawForm())},
                               {"domain", c.cookie.domain()},
                               {"path", c.cookie.path()},
                               {"removed", c.removed},
                               {"at", c.at}});
    QSaveFile f(m_file);
    if (f.open(QIODevice::WriteOnly)) {
        f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        f.write(QJsonDocument(out).toJson(QJsonDocument::Compact));
        f.commit();
    }
    m_expire.start(keepMs + 1000);
}

QUrl CookieJournal::originOf(const QNetworkCookie &cookie)
{
    QUrl url;
    // https also for a cookie without Secure: it goes to the http site all the same.
    url.setScheme(QStringLiteral("https"));
    QString host = cookie.domain();
    if (host.startsWith(QLatin1Char('.')))
        host.remove(0, 1);
    url.setHost(host);
    url.setPath(cookie.path().startsWith(QLatin1Char('/')) ? cookie.path() : QStringLiteral("/"));
    return url;
}

QNetworkCookie CookieJournal::forOrigin(QNetworkCookie cookie)
{
    if (!cookie.domain().startsWith(QLatin1Char('.')))
        cookie.setDomain(QString());
    return cookie;
}

} // namespace skyrix
