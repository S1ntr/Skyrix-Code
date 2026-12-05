#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QUrl>

#include "mcp/McpConfig.h"

#include <functional>
#include <memory>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;
class QTcpServer;

namespace skyrix {

class ISecretStore;

// The tokens of one server, kept in the secret store (never in a file).
struct McpOAuthTokens {
    QString accessToken, refreshToken, scope;
    QDateTime expiresAt; // invalid = unknown
    QString clientId, clientSecret, authMethod;
    QString tokenEndpoint, resource;
    QJsonObject toJson() const;
    static McpOAuthTokens fromJson(const QJsonObject &o);
    bool expired(const QDateTime &now = QDateTime::currentDateTimeUtc()) const
    {
        return expiresAt.isValid() && now.secsTo(expiresAt) < 60;
    }
};

// Signing in to remote MCP servers (MCP authorization, 2025-06-18 and later): the server's
// Protected Resource Metadata (RFC 9728) names its authorization server, whose metadata
// (RFC 8414 / OpenID Connect discovery) gives the endpoints; the client registers itself
// (RFC 7591) unless one is configured; the user signs in in the browser (authorization code
// with PKCE S256, `resource` per RFC 8707) and the code comes back to a loopback port.
// Tokens are refreshed before they expire. Nothing blocks the UI thread.
class McpOAuth : public QObject {
    Q_OBJECT
public:
    using Done = std::function<void(bool ok, const QString &error)>;
    using OpenUrl = std::function<bool(const QUrl &)>;

    McpOAuth(QNetworkAccessManager *nam, ISecretStore *secrets, QObject *parent = nullptr);
    ~McpOAuth() override;

    // Where the browser is sent (tests replace it; default: the system browser).
    void setOpenUrl(OpenUrl open) { m_open = std::move(open); }

    std::optional<McpOAuthTokens> tokens(const QString &serverUrl) const;
    // The access token to send, empty when not signed in.
    QString accessToken(const QString &serverUrl) const;
    bool signedIn(const QString &serverUrl) const { return !accessToken(serverUrl).isEmpty(); }
    bool canRefresh(const QString &serverUrl) const;
    void forget(const QString &serverUrl);

    // A new access token from the refresh token.
    void refresh(const QString &serverUrl, Done done);
    // The whole sign-in. `challenge` is the WWW-Authenticate header of the server's 401/403
    // (may be empty). The URL the browser should open is in pendingUrl() meanwhile.
    void signIn(const QString &serverUrl, const QByteArray &challenge,
                const McpOAuthOptions &options, Done done);
    bool signingIn(const QString &serverUrl) const;
    QUrl pendingUrl(const QString &serverUrl) const;
    void cancel(const QString &serverUrl);

    // Parts, public for tests.
    static QString canonicalResource(const QUrl &server);
    static QString challengeParam(const QByteArray &wwwAuthenticate, const QByteArray &name);
    static QList<QUrl> resourceMetadataUrls(const QUrl &server);
    static QList<QUrl> authServerMetadataUrls(const QUrl &issuer);
    static QString pkceChallenge(const QByteArray &verifier);

private:
    struct Flow;
    void step(const std::shared_ptr<Flow> &f);
    void fetchJson(const QList<QUrl> &urls, int index,
                   std::function<bool(const QJsonObject &)> accept,
                   std::function<void(const QJsonObject &, const QUrl &)> done);
    void startCallback(const std::shared_ptr<Flow> &f);
    void exchange(const std::shared_ptr<Flow> &f, const QString &code);
    void finish(const std::shared_ptr<Flow> &f, const QString &error);
    QNetworkReply *postForm(const QUrl &url, const QList<QPair<QString, QString>> &form,
                            const McpOAuthTokens &client);
    bool save(const McpOAuthTokens &t);
    QString key(const QString &serverUrl) const;

    QPointer<QNetworkAccessManager> m_nam;
    ISecretStore *m_secrets;
    OpenUrl m_open;
    QHash<QString, std::shared_ptr<Flow>> m_flows; // by canonical resource
    QHash<QString, QList<Done>> m_refreshing;      // waiting for the same refresh
    mutable QHash<QString, McpOAuthTokens> m_cache;
};

} // namespace skyrix
