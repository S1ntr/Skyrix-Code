#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantList>

#include <memory>

#include "providers/ProviderCatalog.h"
#include "tools/WebTools.h"

class QNetworkAccessManager;

namespace skyrix {

class IProvider;
class ISecretStore;
class ProviderConnector;
class ProviderRegistry;

// The provider object for one of the user's own providers (OpenAI- or Anthropic-compatible).
std::unique_ptr<IProvider> makeCustomProvider(QNetworkAccessManager *nam, const ProviderSpec &spec);

// Settings → Providers. Owns connection state per provider; keys go only to the
// secret store and are verified against the provider before they are saved.
class ProvidersController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList providers READ providers NOTIFY changed)
    Q_PROPERTY(QVariantList models READ models NOTIFY changed)
    Q_PROPERTY(bool secureStorageAvailable READ secureStorageAvailable CONSTANT)

public:
    ProvidersController(QNetworkAccessManager *nam, ISecretStore *secrets, QString dbConnection,
                        ProviderRegistry *registry, QObject *parent = nullptr);

    // Restores connected providers (cached model lists) and refreshes them in the background.
    void load();

    QVariantList providers() const;
    QVariantList models() const;
    bool secureStorageAvailable() const;

    Q_INVOKABLE void connectProvider(const QString &id, const QString &key, const QString &baseUrl);
    Q_INVOKABLE void removeProvider(const QString &id);
    // The user's own OpenAI-compatible provider; connect it then with its URL (and key).
    // Returns its id. Removing it (removeProvider) deletes the definition too.
    // api: "openai" (Chat Completions) or "anthropic" (Messages API).
    Q_INVOKABLE QString addCustomProvider(const QString &name, bool needsKey,
                                          const QString &api = QStringLiteral("openai"));
    Q_INVOKABLE void refresh(const QString &id);
    // Every connected model provider whose list is older than `maxAgeSecs`: a model the
    // provider releases shows up without a restart.
    void refreshStale(qint64 maxAgeSecs = kModelsMaxAgeSecs);
    // Real runs: refreshStale every hour (load() already refreshed at start).
    void startAutoRefresh();
    static constexpr qint64 kModelsMaxAgeSecs = 6 * 3600;
    // Clears a failed check without touching a key that is already saved.
    Q_INVOKABLE void dismissError(const QString &id);
    Q_INVOKABLE QString providerName(const QString &id) const;
    // A readable name for a model id no source lists right now ("sub:claude:opus" → "Claude Opus").
    Q_INVOKABLE QString modelName(const QString &id) const;
    // Connected web search providers with their keys, for the web_search tool.
    QList<SearchEndpoint> searchEndpoints() const;
    // How the composer offers thinking for a model of `provider`: {kind, off} with kind =
    // levels (effort levels) | toggle (on/off) | fixed (always on) | none; off = it can
    // be switched off (only where the request honours it).
    static QVariantMap thinkingOf(const ModelInfo &m, const QString &provider);

signals:
    void changed();
    void connected(const QString &id);

private:
    struct State {
        QString status = QStringLiteral("idle"); // idle | checking | connected | invalid | error
        QString message;
        bool connected = false;
        QString keyHint;
        QString baseUrl;
        QList<ModelInfo> models;
        QDateTime fetchedAt;
        QDateTime connectedAt;
    };

    void persist(const QString &id);
    void persistModels(const QString &id);
    void forget(const QString &id);
    void applyToRegistry(const QString &id, const QString &key);
    static QString secretName(const QString &id) { return QStringLiteral("provider/") + id; }

    QNetworkAccessManager *m_nam;
    ISecretStore *m_secrets;
    QString m_conn;
    ProviderRegistry *m_registry;
    ProviderConnector *m_connector;
    QHash<QString, State> m_state;
    QTimer m_refreshTimer;
};

} // namespace skyrix
