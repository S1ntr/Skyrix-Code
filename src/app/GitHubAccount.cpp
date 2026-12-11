#include "app/GitHubAccount.h"

#include "app/SessionManager.h"
#include "platform/SecretStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QUrlQuery>
#include <algorithm>
#include <memory>
#include <utility>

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
    m_cloneRoot = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) +
                  QStringLiteral("/GitHub");
    m_ghProgram = QStandardPaths::findExecutable(QStringLiteral("gh"));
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
    if (m_busy || m_state == QLatin1String("connecting"))
        return;
    if (m_clientId.isEmpty()) {
        if (!m_ghProgram.isEmpty())
            signInWithGh();
        return;
    }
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

void GitHubAccount::stopGh()
{
    if (!m_ghProc)
        return;
    QProcess *p = std::exchange(m_ghProc, nullptr);
    p->disconnect(this);
    if (p->state() != QProcess::NotRunning) {
        connect(p, &QProcess::finished, p, &QObject::deleteLater);
        p->kill();
    } else {
        p->deleteLater();
    }
}

void GitHubAccount::signInWithGh()
{
    stopGh();
    const int gen = ++m_generation;
    m_error.clear();
    m_busy = true;
    emit changed();
    auto *p = new QProcess(this);
    m_ghProc = p;
    p->setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GH_PROMPT_DISABLED"), QStringLiteral("1"));
    env.insert(QStringLiteral("NO_COLOR"), QStringLiteral("1"));
    p->setProcessEnvironment(env);
    auto out = std::make_shared<QString>();
    // Non-interactive `gh` prints "One-time code (XXXX-XXXX) …" and the device URL, then
    // waits until the code is approved in the browser.
    connect(p, &QProcess::readyRead, this, [this, p, out, gen] {
        out->append(QString::fromUtf8(p->readAll()));
        if (gen != m_generation || !m_userCode.isEmpty())
            return;
        static const QRegularExpression codeRe(QStringLiteral("\\(([A-Z0-9]{4}-[A-Z0-9]{4})\\)"));
        static const QRegularExpression urlRe(QStringLiteral("(https://\\S+/login/device)"));
        const auto code = codeRe.match(*out);
        if (!code.hasMatch())
            return;
        const auto url = urlRe.match(*out);
        m_userCode = code.captured(1);
        m_verificationUrl =
            url.hasMatch() ? url.captured(1) : m_webBase + QStringLiteral("/login/device");
        m_busy = false;
        setState(QStringLiteral("connecting"));
        openVerification();
    });
    connect(p, &QProcess::errorOccurred, this, [this, gen](QProcess::ProcessError e) {
        if (gen == m_generation && e == QProcess::FailedToStart) {
            stopGh();
            fail(tr("The GitHub CLI could not start."));
        }
    });
    connect(p, &QProcess::finished, this, [this, p, out, gen](int code, QProcess::ExitStatus st) {
        if (gen != m_generation || p != m_ghProc)
            return;
        m_ghProc = nullptr;
        p->deleteLater();
        if (st != QProcess::NormalExit || code != 0) {
            const bool declined = out->contains(QLatin1String("denied"), Qt::CaseInsensitive);
            const bool expired = out->contains(QLatin1String("expired"), Qt::CaseInsensitive);
            fail(declined  ? tr("The sign-in was declined on GitHub.")
                 : expired ? tr("The code expired. Start the sign-in again.")
                           : tr("GitHub did not finish the sign-in. Try again."));
            return;
        }
        // Approved: take the token gh just stored and check it like a pasted one.
        auto *t = new QProcess(this);
        connect(t, &QProcess::finished, this, [this, t, gen](int rc, QProcess::ExitStatus) {
            t->deleteLater();
            if (gen != m_generation)
                return;
            const QString token = QString::fromUtf8(t->readAllStandardOutput()).trimmed();
            if (rc != 0 || token.isEmpty()) {
                fail(tr("GitHub did not finish the sign-in. Try again."));
                return;
            }
            m_userCode.clear();
            adopt(token, true);
        });
        t->start(m_ghProgram, {QStringLiteral("auth"), QStringLiteral("token"),
                               QStringLiteral("--hostname"), QUrl(m_webBase).host()});
    });
    p->start(m_ghProgram, {QStringLiteral("auth"), QStringLiteral("login"), QStringLiteral("--web"),
                           QStringLiteral("--hostname"), QUrl(m_webBase).host(),
                           QStringLiteral("--git-protocol"), QStringLiteral("https"),
                           QStringLiteral("--scopes"), QStringLiteral("repo,read:user")});
    p->closeWriteChannel();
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

void GitHubAccount::previewRepos()
{
    ++m_generation;
    m_login = QStringLiteral("octo");
    auto repo = [](const char *name, const char *owner, const char *desc, bool priv,
                   const char *time) {
        return QVariantMap{
            {"fullName", QString::fromLatin1(owner) + QLatin1Char('/') + QString::fromLatin1(name)},
            {"name", QString::fromLatin1(name)},
            {"owner", QString::fromLatin1(owner)},
            {"description", QString::fromLatin1(desc)},
            {"private", priv},
            {"time", QString::fromLatin1(time)}};
    };
    m_repos = {repo("skyrix-web", "octo", "Marketing site and docs", false, "2h"),
               repo("billing-api", "acme", "Stripe billing service", true, "Wed"),
               repo("dotfiles", "octo", "", false, "Mon"),
               repo("design-tokens", "acme", "Shared colours, type and spacing", true, "2 Dec"),
               repo("cli", "octo", "Command line tools for the platform", false, "28 Nov")};
    m_cloning = QStringLiteral("acme/billing-api");
    m_cloneProgress = 0.42;
    setState(QStringLiteral("signedIn"));
    emit reposChanged();
    emit cloneChanged();
}

void GitHubAccount::cancel()
{
    if (m_state != QLatin1String("connecting") && !m_busy)
        return;
    ++m_generation;
    stopGh();
    m_busy = false;
    m_userCode.clear();
    m_deviceCode.clear();
    m_error.clear();
    setState(m_token.isEmpty() ? QStringLiteral("signedOut") : QStringLiteral("signedIn"));
}

void GitHubAccount::signOut()
{
    ++m_generation;
    m_repos.clear();
    m_cloneUrls.clear();
    m_reposError.clear();
    m_reposLoading = false;
    emit reposChanged();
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

void GitHubAccount::loadRepos()
{
    if (m_token.isEmpty() || m_reposLoading)
        return;
    m_reposLoading = true;
    m_reposError.clear();
    emit reposChanged();
    loadReposPage(1, m_generation, {});
}

void GitHubAccount::loadReposPage(int page, int generation, QVariantList acc)
{
    QNetworkReply *r = getApi(QStringLiteral("/user/repos?per_page=100&sort=pushed&page=%1&"
                                             "affiliation=owner,collaborator,organization_member")
                                  .arg(page),
                              m_token);
    connect(r, &QNetworkReply::finished, this, [this, r, page, generation, acc]() mutable {
        r->deleteLater();
        if (generation != m_generation)
            return;
        const QJsonArray list = QJsonDocument::fromJson(r->readAll()).array();
        if (statusOf(r) != 200) {
            m_reposLoading = false;
            m_reposError =
                statusOf(r) == 0
                    ? tr("Could not reach GitHub. Check your connection.")
                    : tr("GitHub did not list your repositories (error %1).").arg(statusOf(r));
            emit reposChanged();
            return;
        }
        const QDateTime now = QDateTime::currentDateTime();
        for (const QJsonValue &v : list) {
            const QJsonObject o = v.toObject();
            const QString full = o.value("full_name").toString();
            if (full.isEmpty())
                continue;
            m_cloneUrls.insert(full, o.value("clone_url").toString());
            const QDateTime pushed =
                QDateTime::fromString(o.value("pushed_at").toString(), Qt::ISODate).toLocalTime();
            acc.append(QVariantMap{
                {"fullName", full},
                {"name", o.value("name").toString()},
                {"owner", o.value("owner").toObject().value("login").toString()},
                {"description", o.value("description").toString()},
                {"private", o.value("private").toBool()},
                {"time", pushed.isValid() ? SessionManager::relativeTime(pushed, now) : QString()},
                {"defaultBranch", o.value("default_branch").toString()}});
        }
        if (list.size() == 100 && page < 3) {
            loadReposPage(page + 1, generation, acc);
            return;
        }
        m_repos = acc;
        m_reposLoading = false;
        emit reposChanged();
    });
}

QString GitHubAccount::cloneTarget(const QString &root, const QString &name,
                                   const QString &fullName)
{
    for (int i = 1; i < 100; ++i) {
        const QString dir =
            root + QLatin1Char('/') + (i == 1 ? name : name + QStringLiteral("-%1").arg(i));
        if (!QFileInfo::exists(dir) || QDir(dir).isEmpty())
            return dir;
        // Already cloned here: it opens instead of a second copy.
        QFile cfg(dir + QStringLiteral("/.git/config"));
        if (cfg.open(QIODevice::ReadOnly) &&
            QString::fromUtf8(cfg.readAll())
                .contains(fullName + QStringLiteral(".git"), Qt::CaseInsensitive))
            return dir;
    }
    return root + QLatin1Char('/') + name + QStringLiteral("-") +
           QString::number(QDateTime::currentSecsSinceEpoch());
}

void GitHubAccount::cloneRepo(const QString &fullName)
{
    if (!m_cloning.isEmpty() || fullName.isEmpty())
        return;
    const QString url = m_cloneUrls.value(fullName, m_webBase + QLatin1Char('/') + fullName +
                                                        QStringLiteral(".git"));
    QDir().mkpath(m_cloneRoot);
    const QString target =
        cloneTarget(m_cloneRoot, fullName.section(QLatin1Char('/'), -1), fullName);
    m_cloning = fullName;
    m_cloneTarget = target;
    m_cloneProgress = 0;
    m_cloneError.clear();
    emit cloneChanged();
    if (QFileInfo::exists(target + QStringLiteral("/.git"))) {
        QTimer::singleShot(0, this, [this, target] { finishClone(target, {}); });
        return;
    }
    const QString git = QStandardPaths::findExecutable(QStringLiteral("git"));
    if (git.isEmpty()) {
        QTimer::singleShot(0, this, [this] {
            finishClone({}, tr("Git is not installed. Install it from git-scm.com and try again."));
        });
        return;
    }
    auto *proc = new QProcess(this);
    m_cloneProc = proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    // The token reaches git for this clone only: through the environment (not the command
    // line other programs can read) and never into the repository's config.
    if (!m_token.isEmpty() && url.startsWith(QLatin1String("http"))) {
        const QByteArray basic = ("x-access-token:" + m_token.toUtf8()).toBase64();
        env.insert(QStringLiteral("GIT_CONFIG_COUNT"), QStringLiteral("1"));
        env.insert(QStringLiteral("GIT_CONFIG_KEY_0"), QStringLiteral("http.extraHeader"));
        env.insert(QStringLiteral("GIT_CONFIG_VALUE_0"),
                   QStringLiteral("Authorization: Basic ") + QString::fromLatin1(basic));
    }
    proc->setProcessEnvironment(env);
    auto lastLine = std::make_shared<QString>();
    connect(proc, &QProcess::readyReadStandardError, this, [this, proc, lastLine] {
        static const QRegularExpression step(
            QStringLiteral("(Receiving objects|Resolving deltas):\\s+(\\d+)%"));
        const QString chunk = QString::fromUtf8(proc->readAllStandardError());
        for (const QString &line :
             chunk.split(QRegularExpression(QStringLiteral("[\\r\\n]")), Qt::SkipEmptyParts)) {
            *lastLine = line.trimmed();
            const QRegularExpressionMatch m = step.match(line);
            if (!m.hasMatch())
                continue;
            const double p = m.captured(2).toDouble() / 100.0;
            const double at =
                m.captured(1).startsWith(QLatin1String("Rec")) ? 0.05 + 0.85 * p : 0.9 + 0.1 * p;
            if (at > m_cloneProgress) {
                m_cloneProgress = at;
                emit cloneChanged();
            }
        }
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart && m_cloneProc == proc) {
            m_cloneProc = nullptr;
            proc->deleteLater();
            finishClone({}, tr("Git could not be started."));
        }
    });
    connect(proc, &QProcess::finished, this,
            [this, proc, target, lastLine](int code, QProcess::ExitStatus st) {
                if (m_cloneProc != proc) { // cancelled
                    proc->deleteLater();
                    QDir(target).removeRecursively();
                    return;
                }
                m_cloneProc = nullptr;
                proc->deleteLater();
                if (st != QProcess::NormalExit || code != 0) {
                    QDir(target).removeRecursively();
                    QString why = *lastLine;
                    why.remove(QRegularExpression(QStringLiteral("^(fatal|error):\\s*")));
                    finishClone({}, why.isEmpty() ? tr("git clone failed (error %1).").arg(code)
                                                  : tr("Could not clone: %1").arg(why.left(300)));
                    return;
                }
                finishClone(target, {});
            });
    proc->start(git, {QStringLiteral("-c"), QStringLiteral("core.longpaths=true"),
                      QStringLiteral("clone"), QStringLiteral("--progress"), QStringLiteral("--"),
                      url, target});
}

void GitHubAccount::cancelClone()
{
    QProcess *proc = std::exchange(m_cloneProc, nullptr);
    if (!proc)
        return;
    proc->kill(); // its finished() removes the half-done clone (git holds files until then)
    m_cloning.clear();
    m_cloneProgress = 0;
    emit cloneChanged();
}

void GitHubAccount::finishClone(const QString &path, const QString &error)
{
    m_cloning.clear();
    m_cloneProgress = 0;
    m_cloneError = error;
    emit cloneChanged();
    if (!path.isEmpty())
        emit cloned(path);
}

} // namespace skyrix
