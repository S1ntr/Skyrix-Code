#include "app/GitHubAccount.h"

#include "platform/SecretStore.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrlQuery>
#include <algorithm>

namespace skyrix {

namespace {

constexpr int kTimeoutMs = 20000;

QJsonObject jsonOf(QNetworkReply *r) { return QJsonDocument::fromJson(r->readAll()).object(); }

int statusOf(QNetworkReply *r)
{
    return r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

} // namespace

GitHubAccount::GitHubAccount(QNetworkAccessManager *nam, ISecretStore *secrets, QString clientId,
                             QString webBase, QString apiBase, QObject *parent)
    : QObject(parent), m_nam(nam), m_secrets(secrets), m_clientId(std::move(clientId)),
      m_webBase(std::move(webBase)), m_apiBase(std::move(apiBase))
{
    if (!m_secrets)
        return;
    const QJsonObject saved =
        QJsonDocument::fromJson(
            m_secrets->read(QString::fromLatin1(kSecretName)).value_or(QString()).toUtf8())
            .object();
    m_token = saved.value("token").toString();
    if (m_token.isEmpty())
        return;
    // Signed in from the last run; the profile (and that the token still works) refreshes.
    m_login = saved.value("login").toString();
    m_name = saved.value("name").toString();
    m_state = QStringLiteral("signedIn");
    QTimer::singleShot(0, this, [this] { adopt(m_token, false); });
}

bool GitHubAccount::secureStorageAvailable() const { return m_secrets && m_secrets->available(); }

QNetworkReply *GitHubAccount::postForm(const QString &url,
                                       const QList<QPair<QString, QString>> &form)
{
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    req.setRawHeader("Accept", "application/json");
    req.setRawHeader("User-Agent", "SkyrixCode");
    req.setTransferTimeout(kTimeoutMs);
    QUrlQuery q;
    q.setQueryItems(form);
    return m_nam->post(req, q.toString(QUrl::FullyEncoded).toUtf8());
}

QNetworkReply *GitHubAccount::getApi(const QString &path, const QString &token)
{
    QNetworkRequest req{QUrl(m_apiBase + path)};
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    req.setRawHeader("User-Agent", "SkyrixCode");
    req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    req.setTransferTimeout(kTimeoutMs);
    return m_nam->get(req);
}

void GitHubAccount::signIn()
{
    if (m_clientId.isEmpty() || m_busy)
        return;
    const int gen = ++m_generation;
    m_error.clear();
    m_busy = true;
    emit changed();
    QNetworkReply *r =
        postForm(m_webBase + QStringLiteral("/login/device/code"),
                 {{"client_id", m_clientId}, {"scope", QString::fromLatin1(github::kScopes)}});
    connect(r, &QNetworkReply::finished, this, [this, r, gen] {
        r->deleteLater();
        if (gen != m_generation)
            return;
        const QJsonObject o = jsonOf(r);
        m_busy = false;
        if (r->error() != QNetworkReply::NoError || !o.contains("device_code")) {
            fail(r->error() == QNetworkReply::NoError || statusOf(r) > 0
                     ? tr("GitHub did not start the sign-in. Try again.")
                     : tr("Could not reach GitHub. Check your connection."));
            return;
        }
        m_deviceCode = o.value("device_code").toString();
        m_userCode = o.value("user_code").toString();
        m_verificationUrl = o.value("verification_uri").toString();
        m_intervalMs = std::max(m_minPollMs, o.value("interval").toInt(5) * 1000);
        m_expiresAt = QDateTime::currentMSecsSinceEpoch() + o.value("expires_in").toInt(900) * 1000;
        setState(QStringLiteral("connecting"));
        schedulePoll(gen);
    });
}

void GitHubAccount::openVerification()
{
    if (m_userCode.isEmpty())
        return;
    if (m_copy)
        m_copy(m_userCode);
    if (m_open)
        m_open(m_verificationUrl);
}

void GitHubAccount::schedulePoll(int generation)
{
    QTimer::singleShot(m_intervalMs, this, [this, generation] { poll(generation); });
}

void GitHubAccount::poll(int generation)
{
    if (generation != m_generation || m_state != QLatin1String("connecting"))
        return;
    if (QDateTime::currentMSecsSinceEpoch() > m_expiresAt) {
        fail(tr("The code expired. Start the sign-in again."));
        return;
    }
    QNetworkReply *r =
        postForm(m_webBase + QStringLiteral("/login/oauth/access_token"),
                 {{"client_id", m_clientId},
                  {"device_code", m_deviceCode},
                  {"grant_type", QStringLiteral("urn:ietf:params:oauth:grant-type:device_code")}});
    connect(r, &QNetworkReply::finished, this, [this, r, generation] {
        r->deleteLater();
        if (generation != m_generation)
            return;
        const QJsonObject o = jsonOf(r);
        if (const QString token = o.value("access_token").toString(); !token.isEmpty()) {
            adopt(token, true);
            return;
        }
        const QString err = o.value("error").toString();
        if (err == QLatin1String("slow_down"))
            m_intervalMs = std::max(m_intervalMs + 5000, o.value("interval").toInt() * 1000);
        if (err.isEmpty() && r->error() != QNetworkReply::NoError && statusOf(r) == 0) {
            schedulePoll(generation); // offline for a moment: the code is still valid
            return;
        }
        if (err == QLatin1String("authorization_pending") || err == QLatin1String("slow_down")) {
            schedulePoll(generation);
            return;
        }
        fail(err == QLatin1String("access_denied") ? tr("The sign-in was declined on GitHub.")
             : err == QLatin1String("expired_token")
                 ? tr("The code expired. Start the sign-in again.")
                 : tr("GitHub did not finish the sign-in. Try again."));
    });
}

void GitHubAccount::useToken(const QString &tokenIn)
{
    const QString token = tokenIn.trimmed();
    if (token.isEmpty() || m_busy)
        return;
    ++m_generation;
    m_error.clear();
    adopt(token, true);
}

void GitHubAccount::adopt(const QString &token, bool store)
{
    const int gen = m_generation;
    m_busy = true;
    emit changed();
    QNetworkReply *r = getApi(QStringLiteral("/user"), token);
    connect(r, &QNetworkReply::finished, this, [this, r, token, store, gen] {
        r->deleteLater();
        if (gen != m_generation)
            return;
        m_busy = false;
        const int status = statusOf(r);
        const QJsonObject u = jsonOf(r);
        if (status == 401 || status == 403 || (status == 200 && u.value("login").isUndefined())) {
            if (!store && m_secrets)
                m_secrets->remove(QString::fromLatin1(kSecretName));
            m_token.clear();
            m_login.clear();
            m_name.clear();
            m_avatar.clear();
            fail(store ? tr("GitHub did not accept this token.")
                       : tr("GitHub no longer accepts the saved sign-in. Connect again."));
            return;
        }
        if (status != 200) {
            if (store)
                fail(tr("Could not reach GitHub. Check your connection."));
            else
                emit changed(); // offline: the saved sign-in stays
            return;
        }
        m_token = token;
        m_login = u.value("login").toString();
        m_name = u.value("name").toString();
        m_userCode.clear();
        m_deviceCode.clear();
        m_error.clear();
        const QJsonObject saved{{"token", m_token}, {"login", m_login}, {"name", m_name}};
        const bool kept =
            m_secrets && m_secrets->write(QString::fromLatin1(kSecretName),
                                          QString::fromUtf8(
                                              QJsonDocument(saved).toJson(QJsonDocument::Compact)));
        if (!kept && store)
            m_error = tr("Connected for this session only: the system's secret store is not "
                         "available.");
        setState(QStringLiteral("signedIn"));
        loadAvatar(u.value("avatar_url").toString(), gen);
    });
}

void GitHubAccount::loadAvatar(const QString &url, int generation)
{
    if (url.isEmpty())
        return;
    QUrl u(url);
    QUrlQuery q(u);
    q.addQueryItem(QStringLiteral("s"), QStringLiteral("96"));
    u.setQuery(q);
    QNetworkRequest req{u};
    req.setRawHeader("User-Agent", "SkyrixCode");
    req.setTransferTimeout(kTimeoutMs);
    QNetworkReply *r = m_nam->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r, generation] {
        r->deleteLater();
        if (generation != m_generation || r->error() != QNetworkReply::NoError)
            return;
        const QByteArray data = r->readAll();
        QString type = r->header(QNetworkRequest::ContentTypeHeader).toString();
        if (!type.startsWith(QLatin1String("image/")))
            return;
        m_avatar = QStringLiteral("data:") + type + QStringLiteral(";base64,") +
                   QString::fromLatin1(data.toBase64());
        emit changed();
    });
}

void GitHubAccount::openTokenPage()
{
    if (m_open)
        m_open(m_webBase + QStringLiteral("/settings/tokens/new?scopes=repo,read:user&"
                                          "description=Skyrix%20Code"));
}

void GitHubAccount::previewCode()
{
    ++m_generation;
    m_userCode = QStringLiteral("WDJB-MJHT");
    m_verificationUrl = m_webBase + QStringLiteral("/login/device");
    setState(QStringLiteral("connecting"));
}

void GitHubAccount::cancel()
{
    if (m_state != QLatin1String("connecting") && !m_busy)
        return;
    ++m_generation;
    m_busy = false;
    m_userCode.clear();
    m_deviceCode.clear();
    m_error.clear();
    setState(m_token.isEmpty() ? QStringLiteral("signedOut") : QStringLiteral("signedIn"));
}

void GitHubAccount::signOut()
{
    ++m_generation;
    if (m_secrets)
        m_secrets->remove(QString::fromLatin1(kSecretName));
    m_busy = false;
    m_token.clear();
    m_login.clear();
    m_name.clear();
    m_avatar.clear();
    m_userCode.clear();
    m_deviceCode.clear();
    m_error.clear();
    setState(QStringLiteral("signedOut"));
}

void GitHubAccount::fail(const QString &message)
{
    m_busy = false;
    m_error = message;
    m_userCode.clear();
    m_deviceCode.clear();
    setState(m_token.isEmpty() ? QStringLiteral("signedOut") : QStringLiteral("signedIn"));
}

void GitHubAccount::setState(const QString &state)
{
    m_state = state;
    emit changed();
}

} // namespace skyrix
