#include "mcp/McpOAuth.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimeZone>
#include <QTimer>
#include <QUrlQuery>

#include "platform/SecretStore.h"

namespace skyrix {

namespace {

constexpr int kChunk = 900;                     // Credential Manager keeps ~2.5 KB per entry
constexpr int kSignInTimeoutMs = 5 * 60 * 1000; // the browser step

QByteArray randomUrlSafe(int bytes)
{
    QByteArray b(bytes, Qt::Uninitialized);
    QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(b.data()),
                                         reinterpret_cast<quint32 *>(b.data() + (bytes / 4) * 4));
    return b.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

QString origin(const QUrl &u)
{
    QString o = u.scheme().toLower() + QStringLiteral("://") + u.host().toLower();
    if (u.port() > 0 && !((u.scheme() == QLatin1String("https") && u.port() == 443) ||
                          (u.scheme() == QLatin1String("http") && u.port() == 80)))
        o += QLatin1Char(':') + QString::number(u.port());
    return o;
}

QString trimmedPath(const QUrl &u)
{
    QString p = u.path();
    while (p.endsWith(QLatin1Char('/')))
        p.chop(1);
    return p;
}

// "a=1&b=2" with every value percent-encoded (form bodies and the authorization URL).
QByteArray encodeForm(const QList<QPair<QString, QString>> &items)
{
    QByteArray out;
    for (const auto &kv : items) {
        if (!out.isEmpty())
            out += '&';
        out += QUrl::toPercentEncoding(kv.first) + '=' + QUrl::toPercentEncoding(kv.second);
    }
    return out;
}

QString errorText(const QJsonObject &o, const QByteArray &body, int status)
{
    const QString e = o.value("error_description").toString(o.value("error").toString());
    if (!e.isEmpty())
        return e;
    if (!body.trimmed().isEmpty() && body.size() < 300)
        return QStringLiteral("HTTP %1: %2").arg(status).arg(QString::fromUtf8(body.trimmed()));
    return QStringLiteral("HTTP %1").arg(status);
}

} // namespace

// --- Tokens ----------------------------------------------------------------------------

QJsonObject McpOAuthTokens::toJson() const
{
    QJsonObject o{{"access_token", accessToken},
                  {"client_id", clientId},
                  {"token_endpoint", tokenEndpoint},
                  {"resource", resource}};
    if (!refreshToken.isEmpty())
        o.insert("refresh_token", refreshToken);
    if (!scope.isEmpty())
        o.insert("scope", scope);
    if (expiresAt.isValid())
        o.insert("expires_at", expiresAt.toSecsSinceEpoch());
    if (!clientSecret.isEmpty())
        o.insert("client_secret", clientSecret);
    if (!authMethod.isEmpty())
        o.insert("auth_method", authMethod);
    return o;
}

McpOAuthTokens McpOAuthTokens::fromJson(const QJsonObject &o)
{
    McpOAuthTokens t;
    t.accessToken = o.value("access_token").toString();
    t.refreshToken = o.value("refresh_token").toString();
    t.scope = o.value("scope").toString();
    if (o.contains("expires_at"))
        t.expiresAt =
            QDateTime::fromSecsSinceEpoch(o.value("expires_at").toInteger(), QTimeZone::UTC);
    t.clientId = o.value("client_id").toString();
    t.clientSecret = o.value("client_secret").toString();
    t.authMethod = o.value("auth_method").toString();
    t.tokenEndpoint = o.value("token_endpoint").toString();
    t.resource = o.value("resource").toString();
    return t;
}

// --- Parts -----------------------------------------------------------------------------

QString McpOAuth::canonicalResource(const QUrl &server)
{
    return origin(server) + trimmedPath(server);
}

QString McpOAuth::challengeParam(const QByteArray &header, const QByteArray &name)
{
    const QRegularExpression re(
        QString::fromLatin1(R"re((?:^|[\s,])%1\s*=\s*(?:"([^"]*)"|([^\s,]+)))re")
            .arg(QRegularExpression::escape(QString::fromLatin1(name))),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(QString::fromUtf8(header));
    if (!m.hasMatch())
        return {};
    return m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
}

QList<QUrl> McpOAuth::resourceMetadataUrls(const QUrl &server)
{
    const QString o = origin(server), p = trimmedPath(server);
    QList<QUrl> out;
    if (!p.isEmpty())
        out << QUrl(o + QStringLiteral("/.well-known/oauth-protected-resource") + p);
    out << QUrl(o + QStringLiteral("/.well-known/oauth-protected-resource"));
    return out;
}

QList<QUrl> McpOAuth::authServerMetadataUrls(const QUrl &issuer)
{
    const QString o = origin(issuer), p = trimmedPath(issuer);
    if (p.isEmpty())
        return {QUrl(o + QStringLiteral("/.well-known/oauth-authorization-server")),
                QUrl(o + QStringLiteral("/.well-known/openid-configuration"))};
    return {QUrl(o + QStringLiteral("/.well-known/oauth-authorization-server") + p),
            QUrl(o + QStringLiteral("/.well-known/openid-configuration") + p),
            QUrl(o + p + QStringLiteral("/.well-known/openid-configuration"))};
}

QString McpOAuth::pkceChallenge(const QByteArray &verifier)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(verifier, QCryptographicHash::Sha256)
            .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

// --- Storage ---------------------------------------------------------------------------

McpOAuth::McpOAuth(QNetworkAccessManager *nam, ISecretStore *secrets, QObject *parent)
    : QObject(parent), m_nam(nam), m_secrets(secrets),
      m_open([](const QUrl &u) { return QDesktopServices::openUrl(u); })
{
}

QString McpOAuth::key(const QString &serverUrl) const
{
    return QStringLiteral("mcp-oauth:") + canonicalResource(QUrl(serverUrl));
}

std::optional<McpOAuthTokens> McpOAuth::tokens(const QString &serverUrl) const
{
    const QString k = key(serverUrl);
    if (const auto it = m_cache.constFind(k); it != m_cache.cend())
        return it->accessToken.isEmpty() ? std::nullopt : std::optional(*it);
    McpOAuthTokens t;
    if (m_secrets) {
        // Stored in pieces: "<key>" holds how many, "<key>#0"… the JSON.
        const int parts = m_secrets->read(k).value_or(QString()).toInt();
        QString json;
        for (int i = 0; i < parts; ++i)
            json += m_secrets->read(k + QLatin1Char('#') + QString::number(i)).value_or(QString());
        t = McpOAuthTokens::fromJson(QJsonDocument::fromJson(json.toUtf8()).object());
    }
    m_cache.insert(k, t);
    return t.accessToken.isEmpty() ? std::nullopt : std::optional(t);
}

QString McpOAuth::accessToken(const QString &serverUrl) const
{
    const auto t = tokens(serverUrl);
    return t ? t->accessToken : QString();
}

bool McpOAuth::canRefresh(const QString &serverUrl) const
{
    const auto t = tokens(serverUrl);
    return t && !t->refreshToken.isEmpty() && !t->tokenEndpoint.isEmpty();
}

bool McpOAuth::save(const McpOAuthTokens &t)
{
    const QString k = QStringLiteral("mcp-oauth:") + t.resource;
    m_cache.insert(k, t);
    if (!m_secrets || !m_secrets->available())
        return false; // kept for this run only: never written in plain text
    const QString json =
        QString::fromUtf8(QJsonDocument(t.toJson()).toJson(QJsonDocument::Compact));
    const int parts = int((json.size() + kChunk - 1) / kChunk);
    const int old = m_secrets->read(k).value_or(QString()).toInt();
    for (int i = 0; i < parts; ++i)
        if (!m_secrets->write(k + QLatin1Char('#') + QString::number(i),
                              json.mid(i * kChunk, kChunk)))
            return false;
    for (int i = parts; i < old; ++i)
        m_secrets->remove(k + QLatin1Char('#') + QString::number(i));
    return m_secrets->write(k, QString::number(parts));
}

void McpOAuth::forget(const QString &serverUrl)
{
    const QString k = key(serverUrl);
    cancel(serverUrl);
    m_cache.insert(k, {});
    if (!m_secrets)
        return;
    const int parts = m_secrets->read(k).value_or(QString()).toInt();
    for (int i = 0; i < parts; ++i)
        m_secrets->remove(k + QLatin1Char('#') + QString::number(i));
    m_secrets->remove(k);
}

// --- HTTP ------------------------------------------------------------------------------

void McpOAuth::fetchJson(const QList<QUrl> &urls, int index,
                         std::function<bool(const QJsonObject &)> accept,
                         std::function<void(const QJsonObject &, const QUrl &)> done)
{
    if (index >= urls.size() || !m_nam)
        return done({}, {});
    QNetworkRequest req(urls[index]);
    req.setRawHeader("Accept", "application/json");
    req.setRawHeader("MCP-Protocol-Version", "2025-06-18");
    req.setTransferTimeout(15000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        if (status == 200 && accept(o))
            return done(o, urls[index]);
        fetchJson(urls, index + 1, accept, done);
    });
}

QNetworkReply *McpOAuth::postForm(const QUrl &url, const QList<QPair<QString, QString>> &form,
                                  const McpOAuthTokens &client)
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(30000);
    QByteArray body = encodeForm(form);
    if (!client.clientSecret.isEmpty()) {
        if (client.authMethod == QLatin1String("client_secret_basic")) {
            const QByteArray cred = QUrl::toPercentEncoding(client.clientId) + ':' +
                                    QUrl::toPercentEncoding(client.clientSecret);
            req.setRawHeader("Authorization", "Basic " + cred.toBase64());
        } else {
            body += "&client_secret=" + QUrl::toPercentEncoding(client.clientSecret);
        }
    }
    return m_nam->post(req, body);
}

// --- Refresh ---------------------------------------------------------------------------

void McpOAuth::refresh(const QString &serverUrl, Done done)
{
    const QString k = key(serverUrl);
    const auto t = tokens(serverUrl);
    if (!t || t->refreshToken.isEmpty() || t->tokenEndpoint.isEmpty() || !m_nam) {
        if (done)
            done(false, tr("Sign in again: there is no refresh token."));
        return;
    }
    const bool running = m_refreshing.contains(k);
    m_refreshing[k].append(std::move(done));
    if (running)
        return;
    QNetworkReply *reply = postForm(QUrl(t->tokenEndpoint),
                                    {{"grant_type", "refresh_token"},
                                     {"refresh_token", t->refreshToken},
                                     {"client_id", t->clientId},
                                     {"resource", t->resource}},
                                    *t);
    connect(reply, &QNetworkReply::finished, this, [this, reply, k, old = *t] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        QString error;
        if (status == 200 && !o.value("access_token").toString().isEmpty()) {
            McpOAuthTokens n = old;
            n.accessToken = o.value("access_token").toString();
            if (!o.value("refresh_token").toString().isEmpty()) // rotated
                n.refreshToken = o.value("refresh_token").toString();
            const qint64 in = o.value("expires_in").toInteger();
            n.expiresAt = in > 0 ? QDateTime::currentDateTimeUtc().addSecs(in) : QDateTime();
            if (o.contains("scope"))
                n.scope = o.value("scope").toString();
            save(n);
        } else {
            error = tr("Refreshing the sign-in failed: %1").arg(errorText(o, body, status));
            // A refresh token the server rejects is dead: sign in again.
            if (status == 400 || status == 401) {
                McpOAuthTokens n = old;
                n.refreshToken.clear();
                save(n);
            }
        }
        for (const Done &d : m_refreshing.take(k))
            if (d)
                d(error.isEmpty(), error);
    });
}

// --- Sign-in ---------------------------------------------------------------------------

struct McpOAuth::Flow {
    QString serverUrl, resource;
    QByteArray challenge;
    McpOAuthOptions options;
    Done done;
    enum class Stage { Resource, AuthServer, Callback, Register, Browser } stage = Stage::Resource;
    QString issuer;
    QStringList resourceScopes;
    QJsonObject meta; // authorization server metadata
    McpOAuthTokens client;
    QByteArray verifier, state;
    QUrl redirect, authUrl;
    QPointer<QTcpServer> callback;
    QPointer<QTimer> timeout;
    bool over = false;
};

McpOAuth::~McpOAuth()
{
    for (const auto &f : std::as_const(m_flows))
        f->done = nullptr;
}

bool McpOAuth::signingIn(const QString &serverUrl) const
{
    return m_flows.contains(canonicalResource(QUrl(serverUrl)));
}

QUrl McpOAuth::pendingUrl(const QString &serverUrl) const
{
    const auto f = m_flows.value(canonicalResource(QUrl(serverUrl)));
    return f ? f->authUrl : QUrl();
}

void McpOAuth::cancel(const QString &serverUrl)
{
    if (const auto f = m_flows.value(canonicalResource(QUrl(serverUrl))))
        finish(f, tr("Sign-in was cancelled."));
}

void McpOAuth::signIn(const QString &serverUrl, const QByteArray &challenge,
                      const McpOAuthOptions &options, Done done)
{
    const QString resource = canonicalResource(QUrl(serverUrl));
    if (const auto old = m_flows.value(resource)) // a second click restarts it
        finish(old, tr("Sign-in was started again."));
    auto f = std::make_shared<Flow>();
    f->serverUrl = serverUrl;
    f->resource = resource;
    f->challenge = challenge;
    f->options = options;
    f->done = std::move(done);
    f->verifier = randomUrlSafe(48);
    f->state = randomUrlSafe(24);
    m_flows.insert(resource, f);
    if (!m_nam)
        return finish(f, tr("No network access."));
    step(f);
}

void McpOAuth::finish(const std::shared_ptr<Flow> &f, const QString &error)
{
    if (f->over)
        return;
    f->over = true;
    if (f->callback) {
        f->callback->close();
        f->callback->deleteLater();
    }
    if (f->timeout)
        f->timeout->deleteLater();
    if (m_flows.value(f->resource) == f)
        m_flows.remove(f->resource);
    if (f->done)
        f->done(error.isEmpty(), error);
}

void McpOAuth::step(const std::shared_ptr<Flow> &f)
{
    if (f->over)
        return;
    using Stage = Flow::Stage;
    switch (f->stage) {
    case Stage::Resource: {
        if (!f->options.authServerMetadataUrl.isEmpty()) {
            f->stage = Stage::AuthServer;
            return step(f);
        }
        // Where the server says its metadata is, then the well-known places.
        QList<QUrl> urls;
        const QString hinted = challengeParam(f->challenge, "resource_metadata");
        if (!hinted.isEmpty())
            urls << QUrl(f->serverUrl).resolved(QUrl(hinted));
        urls << resourceMetadataUrls(QUrl(f->serverUrl));
        fetchJson(
            urls, 0,
            [](const QJsonObject &o) {
                return !o.value("authorization_servers").toArray().isEmpty();
            },
            [this, f](const QJsonObject &o, const QUrl &) {
                if (!o.isEmpty()) {
                    f->issuer = o.value("authorization_servers").toArray().first().toString();
                    for (const auto &s : o.value("scopes_supported").toArray())
                        f->resourceScopes << s.toString();
                } else {
                    // Servers from before RFC 9728: the server's own origin is the issuer.
                    f->issuer = origin(QUrl(f->serverUrl));
                }
                f->stage = Flow::Stage::AuthServer;
                step(f);
            });
        return;
    }
    case Stage::AuthServer: {
        const QList<QUrl> urls = f->options.authServerMetadataUrl.isEmpty()
                                     ? authServerMetadataUrls(QUrl(f->issuer))
                                     : QList<QUrl>{QUrl(f->options.authServerMetadataUrl)};
        fetchJson(
            urls, 0,
            [](const QJsonObject &o) {
                return o.contains("authorization_endpoint") && o.contains("token_endpoint");
            },
            [this, f](const QJsonObject &o, const QUrl &) {
                if (o.isEmpty()) {
                    // 2025-03-26 servers without metadata: the default paths at the issuer.
                    const QString base = origin(QUrl(f->issuer));
                    f->meta = {{"authorization_endpoint", base + QStringLiteral("/authorize")},
                               {"token_endpoint", base + QStringLiteral("/token")},
                               {"registration_endpoint", base + QStringLiteral("/register")}};
                } else {
                    f->meta = o;
                }
                const QJsonArray methods =
                    f->meta.value("code_challenge_methods_supported").toArray();
                if (!methods.isEmpty() && !methods.contains(QStringLiteral("S256")))
                    return finish(f, tr("The server's sign-in does not support PKCE (S256), "
                                        "which Skyrix requires."));
                f->stage = Flow::Stage::Callback;
                step(f);
            });
        return;
    }
    case Stage::Callback:
        startCallback(f);
        if (f->over)
            return;
        f->stage = Stage::Register;
        return step(f);
    case Stage::Register: {
        f->client.tokenEndpoint = f->meta.value("token_endpoint").toString();
        f->client.resource = f->resource;
        if (!f->options.clientId.isEmpty()) {
            f->client.clientId = f->options.clientId;
            f->stage = Stage::Browser;
            return step(f);
        }
        const QString reg = f->meta.value("registration_endpoint").toString();
        if (reg.isEmpty())
            return finish(f, tr("The server does not let apps register themselves. Add a "
                                "client ID (\"oauth\": {\"clientId\": …}) to its configuration."));
        const QJsonObject body{{"client_name", "Skyrix Code"},
                               {"redirect_uris", QJsonArray{f->redirect.toString()}},
                               {"grant_types", QJsonArray{"authorization_code", "refresh_token"}},
                               {"response_types", QJsonArray{"code"}},
                               {"token_endpoint_auth_method", "none"}};
        QNetworkRequest req{QUrl(reg)};
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        req.setRawHeader("Accept", "application/json");
        req.setTransferTimeout(30000);
        QNetworkReply *reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::finished, this, [this, f, reply] {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray data = reply->readAll();
            const QJsonObject o = QJsonDocument::fromJson(data).object();
            if (status / 100 != 2 || o.value("client_id").toString().isEmpty())
                return finish(f, tr("Registering Skyrix with the server failed: %1")
                                     .arg(errorText(o, data, status)));
            f->client.clientId = o.value("client_id").toString();
            f->client.clientSecret = o.value("client_secret").toString();
            f->client.authMethod = o.value("token_endpoint_auth_method").toString();
            f->stage = Flow::Stage::Browser;
            step(f);
        });
        return;
    }
    case Stage::Browser: {
        // Scopes: the configuration's, else what the server asked for, else what it lists.
        QString scope = f->options.scopes.trimmed();
        if (scope.isEmpty())
            scope = challengeParam(f->challenge, "scope");
        if (scope.isEmpty())
            scope = f->resourceScopes.join(QLatin1Char(' '));
        const QJsonArray asScopes = f->meta.value("scopes_supported").toArray();
        if (!scope.isEmpty() && asScopes.contains(QStringLiteral("offline_access")) &&
            !scope.split(QLatin1Char(' ')).contains(QStringLiteral("offline_access")))
            scope += QStringLiteral(" offline_access"); // so it can be refreshed
        QUrl auth(f->meta.value("authorization_endpoint").toString());
        QList<QPair<QString, QString>> params{{"response_type", "code"},
                                              {"client_id", f->client.clientId},
                                              {"redirect_uri", f->redirect.toString()},
                                              {"code_challenge", pkceChallenge(f->verifier)},
                                              {"code_challenge_method", "S256"},
                                              {"state", QString::fromLatin1(f->state)},
                                              {"resource", f->resource}};
        if (!scope.isEmpty())
            params.append({"scope", scope});
        const QString existing = auth.query(QUrl::FullyEncoded);
        auth.setQuery((existing.isEmpty() ? QString() : existing + QLatin1Char('&')) +
                          QString::fromLatin1(encodeForm(params)),
                      QUrl::StrictMode);
        f->authUrl = auth;
        f->timeout = new QTimer(this);
        f->timeout->setSingleShot(true);
        connect(f->timeout, &QTimer::timeout, this,
                [this, f] { finish(f, tr("Sign-in timed out: the browser did not come back.")); });
        f->timeout->start(kSignInTimeoutMs);
        if (m_open && !m_open(auth))
            return finish(f, tr("The browser could not be opened."));
        return;
    }
    }
}

void McpOAuth::startCallback(const std::shared_ptr<Flow> &f)
{
    f->callback = new QTcpServer(this);
    if (!f->callback->listen(QHostAddress::LocalHost, quint16(f->options.callbackPort)))
        return finish(f, tr("Port %1 for the sign-in could not be opened: %2")
                             .arg(f->options.callbackPort)
                             .arg(f->callback->errorString()));
    f->redirect =
        QUrl(QStringLiteral("http://localhost:%1/callback").arg(f->callback->serverPort()));
    connect(f->callback, &QTcpServer::newConnection, this, [this, f] {
        while (QTcpSocket *s = f->callback ? f->callback->nextPendingConnection() : nullptr) {
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            auto buf = std::make_shared<QByteArray>();
            connect(s, &QTcpSocket::readyRead, this, [this, f, s, buf] {
                buf->append(s->readAll());
                if (!buf->contains("\r\n\r\n") || buf->size() > 64 * 1024)
                    return;
                const QList<QByteArray> line = buf->left(buf->indexOf("\r\n")).split(' ');
                const QUrl target(QStringLiteral("http://localhost") +
                                  QString::fromLatin1(line.value(1)));
                auto reply = [s](int status, const QString &title, const QString &text) {
                    const QByteArray html =
                        QStringLiteral(
                            "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>"
                            "Skyrix Code</title><style>body{font:15px system-ui,sans-serif;"
                            "background:#0b0b0c;color:#e8e8ea;display:flex;height:100vh;"
                            "margin:0;align-items:center;justify-content:center}"
                            "div{max-width:420px;text-align:center}h1{font-size:18px;"
                            "font-weight:600;margin:0 0 8px}p{color:#9a9aa2;margin:0}"
                            "</style></head><body><div><h1>%1</h1><p>%2</p></div></body>"
                            "</html>")
                            .arg(title, text)
                            .toUtf8();
                    s->write("HTTP/1.1 " + QByteArray::number(status) +
                             (status == 200 ? " OK" : " Error") +
                             "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " +
                             QByteArray::number(html.size()) + "\r\nConnection: close\r\n\r\n" +
                             html);
                    s->disconnectFromHost();
                };
                if (target.path() != QLatin1String("/callback") || f->over) {
                    reply(404, QStringLiteral("Not found"), QString());
                    return;
                }
                const QUrlQuery q(target);
                if (q.queryItemValue("state", QUrl::FullyDecoded).toLatin1() != f->state) {
                    reply(400, tr("Sign-in failed"),
                          tr("The answer does not belong to this sign-in."));
                    return;
                }
                if (q.hasQueryItem("error")) {
                    const QString why =
                        q.queryItemValue("error_description", QUrl::FullyDecoded).isEmpty()
                            ? q.queryItemValue("error", QUrl::FullyDecoded)
                            : q.queryItemValue("error_description", QUrl::FullyDecoded);
                    reply(200, tr("Sign-in failed"), why.toHtmlEscaped());
                    return finish(f, tr("The server refused the sign-in: %1").arg(why));
                }
                const QString code = q.queryItemValue("code", QUrl::FullyDecoded);
                if (code.isEmpty()) {
                    reply(400, tr("Sign-in failed"), tr("The answer has no code."));
                    return;
                }
                reply(200, tr("Signed in"),
                      tr("You can close this tab and go back to Skyrix Code."));
                exchange(f, code);
            });
        }
    });
}

void McpOAuth::exchange(const std::shared_ptr<Flow> &f, const QString &code)
{
    if (f->timeout)
        f->timeout->stop();
    QNetworkReply *reply = postForm(QUrl(f->client.tokenEndpoint),
                                    {{"grant_type", "authorization_code"},
                                     {"code", code},
                                     {"redirect_uri", f->redirect.toString()},
                                     {"client_id", f->client.clientId},
                                     {"code_verifier", QString::fromLatin1(f->verifier)},
                                     {"resource", f->resource}},
                                    f->client);
    connect(reply, &QNetworkReply::finished, this, [this, f, reply] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        if (status != 200 || o.value("access_token").toString().isEmpty())
            return finish(f, tr("Getting the token failed: %1").arg(errorText(o, body, status)));
        McpOAuthTokens t = f->client;
        t.accessToken = o.value("access_token").toString();
        t.refreshToken = o.value("refresh_token").toString();
        t.scope = o.value("scope").toString();
        const qint64 in = o.value("expires_in").toInteger();
        if (in > 0)
            t.expiresAt = QDateTime::currentDateTimeUtc().addSecs(in);
        save(t);
        finish(f, {});
    });
}

} // namespace skyrix
