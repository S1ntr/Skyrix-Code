#include "ui/BrowserCookies.h"

#ifdef SKYRIX_HAS_WEBENGINE
#include "core/CookieJournal.h"

#include <QWebEngineCookieStore>
#include <QtWebEngineQuick/qquickwebengineprofile.h>
#endif

namespace skyrix::qml {

void BrowserCookies::keep(QObject *profile, const QString &folder)
{
#ifdef SKYRIX_HAS_WEBENGINE
    auto *p = qobject_cast<QQuickWebEngineProfile *>(profile);
    if (!p || folder.isEmpty())
        return;
    QWebEngineCookieStore *store = p->cookieStore();
    auto *journal = new CookieJournal(folder + QStringLiteral("/recent-cookies.json"), p);
    connect(store, &QWebEngineCookieStore::cookieAdded, journal,
            [journal](const QNetworkCookie &c) { journal->note(c, false); });
    connect(store, &QWebEngineCookieStore::cookieRemoved, journal,
            [journal](const QNetworkCookie &c) { journal->note(c, true); });
    for (const CookieJournal::Change &c : journal->pending()) {
        const QNetworkCookie cookie = CookieJournal::forOrigin(c.cookie);
        const QUrl origin = CookieJournal::originOf(c.cookie);
        if (c.removed)
            store->deleteCookie(cookie, origin);
        else
            store->setCookie(cookie, origin);
    }
#else
    Q_UNUSED(profile)
    Q_UNUSED(folder)
#endif
}

} // namespace skyrix::qml
