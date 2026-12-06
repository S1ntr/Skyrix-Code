#include "app/UpdatesController.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QProcess>
#include <QUrl>

#include "core/AppHome.h"
#include "core/AppInfo.h"
#include "core/LayoutStateStore.h"

namespace skyrix {

UpdatesController::UpdatesController(QNetworkAccessManager *nam, LayoutStateStore *settings,
                                     QObject *parent)
    : QObject(parent), m_nam(nam), m_settings(settings)
{
    auto value = [this](const char *key, const QString &fallback) {
        return m_settings ? m_settings->globalValue(QLatin1String(key), fallback).toString()
                          : fallback;
    };
    // A beta build keeps getting betas until the user says otherwise.
    m_channel = value("updates.channel", currentVersion().contains(QLatin1Char('-'))
                                             ? QStringLiteral("beta")
                                             : QStringLiteral("stable"));
    m_autoCheck = value("updates.autoCheck", QStringLiteral("true")) == QLatin1String("true");
    m_lastChecked = value("updates.lastChecked", QString());
    m_dismissed = value("updates.dismissed", QString());
    // A long-running app still hears of a new version the same day.
    m_timer = new QTimer(this);
    m_timer->setInterval(3600 * 1000);
    connect(m_timer, &QTimer::timeout, this, &UpdatesController::checkIfDue);
}

void UpdatesController::startAutoChecks()
{
    // Shortly after start (not in the way of the first paint), then every hour.
    QTimer::singleShot(8000, this, &UpdatesController::checkIfDue);
    m_timer->start();
}

QString UpdatesController::currentVersion() const { return AppInfo::version(); }

void UpdatesController::setChannel(const QString &c)
{
    const QString ch = c == QLatin1String("beta") ? c : QStringLiteral("stable");
    if (ch == m_channel)
        return;
    m_channel = ch;
    if (m_settings)
        m_settings->setGlobalValue(QStringLiteral("updates.channel"), ch);
    emit changed();
}

void UpdatesController::setAutoCheck(bool on)
{
    if (on == m_autoCheck)
        return;
    m_autoCheck = on;
    if (m_settings)
        m_settings->setGlobalValue(QStringLiteral("updates.autoCheck"),
                                   on ? QStringLiteral("true") : QStringLiteral("false"));
    emit changed();
}

QVariantList UpdatesController::releases() const
{
    QVariantList out;
    const bool beta = m_channel == QLatin1String("beta");
    for (const Release &r : m_releases) {
        if (r.prerelease && !beta)
            continue;
        out.append(QVariantMap{{"version", r.version},
                               {"name", r.name},
                               {"notes", r.notes},
                               {"date", r.published.isValid()
                                            ? r.published.toLocalTime().date().toString(Qt::ISODate)
                                            : QString()},
                               {"prerelease", r.prerelease},
                               {"current", updates::compare(r.version, currentVersion()) == 0},
                               {"newer", updates::compare(r.version, currentVersion()) > 0},
                               {"page", r.page},
                               {"installable", !updates::assetFor(r).url.isEmpty()}});
    }
    return out;
}

QVariantMap UpdatesController::available() const
{
    const Release *r = updates::newest(m_releases, m_channel, currentVersion());
    if (!r)
        return {};
    return {{"version", r->version},
            {"prerelease", r->prerelease},
            {"installable", !updates::assetFor(*r).url.isEmpty()}};
}

void UpdatesController::checkIfDue()
{
    if (!m_autoCheck || checking())
        return;
    const QDateTime last = QDateTime::fromString(m_lastChecked, Qt::ISODate);
    if (last.isValid() && last.secsTo(QDateTime::currentDateTimeUtc()) < 6 * 3600)
        return;
    check();
}

void UpdatesController::dismissNotice(const QString &version)
{
    m_dismissed = version;
    if (m_settings)
        m_settings->setGlobalValue(QStringLiteral("updates.dismissed"), version);
}

void UpdatesController::check()
{
    if (checking() || !m_nam)
        return;
    QNetworkRequest req(QUrl(QStringLiteral("https://api.github.com/repos/%1/releases?per_page=30")
                                 .arg(QLatin1String(updates::kRepository))));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("User-Agent", "SkyrixCode-Updater");
    m_check = m_nam->get(req);
    connect(m_check, &QNetworkReply::finished, this, &UpdatesController::finishCheck);
    m_error.clear();
    emit changed();
}

void UpdatesController::finishCheck()
{
    QNetworkReply *reply = m_check;
    m_check = nullptr;
    if (!reply)
        return;
    reply->deleteLater();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200) {
        // A private repository answers 404 to everyone without access.
        m_error = status == 404 ? tr("No public releases yet.")
                                : tr("Could not reach GitHub: %1").arg(reply->errorString());
        emit changed();
        return;
    }
    m_releases = updates::parse(reply->readAll());
    m_lastChecked = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    if (m_settings)
        m_settings->setGlobalValue(QStringLiteral("updates.lastChecked"), m_lastChecked);
    emit changed();
    if (const Release *r = updates::newest(m_releases, m_channel, currentVersion());
        r && r->version != m_dismissed)
        emit updateFound(r->version);
}

void UpdatesController::install(const QString &version)
{
    if (downloading())
        return;
    const Release *release = nullptr;
    for (const Release &r : m_releases)
        if (r.version == version)
            release = &r;
    const ReleaseAsset asset = release ? updates::assetFor(*release) : ReleaseAsset{};
    if (asset.url.isEmpty()) {
        m_error = tr("This release has no installer for this system.");
        emit changed();
        return;
    }
    const QString dir = QDir(appHomeDir()).filePath(QStringLiteral("updates"));
    QDir().mkpath(dir);
    m_file.setFileName(QDir(dir).filePath(asset.name));
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_error = tr("Cannot save the installer to %1.").arg(QDir::toNativeSeparators(dir));
        emit changed();
        return;
    }
    QNetworkRequest req{QUrl(asset.url)};
    req.setRawHeader("User-Agent", "SkyrixCode-Updater");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    m_progress = 0;
    m_error.clear();
    m_download = m_nam->get(req);
    connect(m_download, &QNetworkReply::readyRead, this,
            [this] { m_file.write(m_download->readAll()); });
    connect(m_download, &QNetworkReply::downloadProgress, this,
            [this, size = asset.size](qint64 got, qint64 total) {
                m_progress = qreal(got) / qreal(total > 0 ? total : std::max<qint64>(size, 1));
                emit changed();
            });
    connect(m_download, &QNetworkReply::finished, this, &UpdatesController::finishDownload);
    emit changed();
}

void UpdatesController::cancelInstall()
{
    if (m_download)
        m_download->abort();
}

void UpdatesController::finishDownload()
{
    QNetworkReply *reply = m_download;
    m_download = nullptr;
    if (!reply)
        return;
    reply->deleteLater();
    m_file.write(reply->readAll());
    m_file.close();
    if (reply->error() != QNetworkReply::NoError) {
        m_file.remove();
        if (reply->error() != QNetworkReply::OperationCanceledError)
            m_error = tr("The download failed: %1").arg(reply->errorString());
        emit changed();
        return;
    }
    const QString path = m_file.fileName();
    emit changed();
#if defined(Q_OS_WIN)
    // The installer replaces the app: it runs on its own, Skyrix closes for it.
    if (QProcess::startDetached(path, {QStringLiteral("/SP-"), QStringLiteral("/SILENT"),
                                       QStringLiteral("/NOCANCEL")})) {
        emit quitForInstall();
        return;
    }
#elif defined(Q_OS_LINUX)
    // An AppImage: next to the old one, executable; the user starts it.
    QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::ExeOwner);
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    return;
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(path)); // macOS: the .dmg to drag over
}

} // namespace skyrix
