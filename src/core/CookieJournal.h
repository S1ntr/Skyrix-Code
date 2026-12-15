#pragma once

#include <QDateTime>
#include <QList>
#include <QNetworkCookie>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>

namespace skyrix {

// The cookie changes of the last minute, in a file of their own. Chromium writes cookies to
// disk half a minute late: after a crash the newest (a login, a token the site has just
// renewed) would be missing and the user signed out. They are put back from here. Older
// changes are in Chromium's own file and leave this one.
class CookieJournal : public QObject {
    Q_OBJECT
public:
    struct Change {
        QNetworkCookie cookie;
        bool removed = false;
        qint64 at = 0; // ms since the epoch
    };

    // Reads what the last run left: pending().
    explicit CookieJournal(const QString &file, QObject *parent = nullptr);
    ~CookieJournal() override;

    // Changes of the last run that Chromium may not have saved, oldest first.
    QList<Change> pending() const { return m_pending; }
    void note(const QNetworkCookie &cookie, bool removed);
    void flush();

    // The address a cookie is set for, and the cookie as it is to be set there: one that
    // belongs to a single host names no domain (it would spread to its subdomains).
    static QUrl originOf(const QNetworkCookie &cookie);
    static QNetworkCookie forOrigin(QNetworkCookie cookie);

    int keepMs = 60000; // Chromium saves after 30 s
    int writeDelayMs = 100;

private:
    void drop();

    QString m_file;
    QList<Change> m_pending;
    QList<Change> m_changes; // oldest first
    QTimer m_write;
    QTimer m_expire;
};

} // namespace skyrix
