#pragma once

#include <QFile>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

#include "core/Updates.h"

class QNetworkAccessManager;

namespace skyrix {

class LayoutStateStore;

// Settings → Updates: the releases on GitHub (stable, or beta too), what is new in each,
// and installing a newer one. Checks by itself every few hours unless turned off, and says so
// when a newer version is out (once per version, until the user updates). Settings in
// ~/.skyrix-code/layout.ini (updates.*); downloads in ~/.skyrix-code/updates.
class UpdatesController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(QString channel READ channel WRITE setChannel NOTIFY changed) // stable | beta
    Q_PROPERTY(bool autoCheck READ autoCheck WRITE setAutoCheck NOTIFY changed)
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString lastChecked READ lastChecked NOTIFY changed) // ISO time, "" never
    // [{version, name, notes, date, prerelease, current, newer, page, installable}] newest first.
    Q_PROPERTY(QVariantList releases READ releases NOTIFY changed)
    Q_PROPERTY(
        QVariantMap available READ available NOTIFY changed) // the newest for the channel, or {}
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(qreal progress READ progress NOTIFY changed)

public:
    UpdatesController(QNetworkAccessManager *nam, LayoutStateStore *settings,
                      QObject *parent = nullptr);

    QString currentVersion() const;
    QString channel() const { return m_channel; }
    void setChannel(const QString &c);
    bool autoCheck() const { return m_autoCheck; }
    void setAutoCheck(bool on);
    bool checking() const { return m_check != nullptr; }
    QString error() const { return m_error; }
    QString lastChecked() const { return m_lastChecked; }
    QVariantList releases() const;
    QVariantMap available() const;
    bool downloading() const { return m_download != nullptr; }
    qreal progress() const { return m_progress; }

    Q_INVOKABLE void check();
    // At start and every hour: a check when the last one is old enough (and the user allows it).
    Q_INVOKABLE void checkIfDue();
    // Real runs (not dev or test runs): checkIfDue soon after start and every hour.
    void startAutoChecks();
    // "Later" on the new-version notice: no notice again for this version.
    Q_INVOKABLE void dismissNotice(const QString &version);
    Q_INVOKABLE void install(const QString &version);
    Q_INVOKABLE void cancelInstall();

signals:
    void changed();
    // A check found something newer than this version, not dismissed yet (for a notice).
    void updateFound(const QString &version);
    // The installer runs: the app should quit so it can replace the files.
    void quitForInstall();

private:
    void finishCheck();
    void finishDownload();

    QNetworkAccessManager *m_nam = nullptr;
    LayoutStateStore *m_settings = nullptr;
    QString m_channel;
    bool m_autoCheck = true;
    QString m_error;
    QString m_lastChecked;
    QList<Release> m_releases;
    QPointer<QNetworkReply> m_check;
    QPointer<QNetworkReply> m_download;
    QFile m_file;
    qreal m_progress = 0;
    QString m_dismissed; // the version whose notice the user put off
    QTimer *m_timer = nullptr;
};

} // namespace skyrix
