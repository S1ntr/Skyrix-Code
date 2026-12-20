#pragma once

#include <QJsonArray>

#include <QJsonObject>
#include <QList>
#include <QNetworkRequest>
#include <QString>
#include <QUrlQuery>

#include "providers/ProviderTypes.h"

namespace skyrix {

enum class AuthStyle {
    AnthropicKey, // x-api-key + anthropic-version
    Bearer,       // Authorization: Bearer <key>
    GoogleKey,    // x-goog-api-key
    Header,       // key in a provider-specific header (ProviderSpec::keyHeader)
    None,         // local servers / free services
};

enum class ProviderKind { Model, Search };

// Static description of a provider Skyrix can connect to. Everything about its
// *models* comes from the provider's own API at runtime (see parseModels).
struct ProviderSpec {
    ProviderKind kind = ProviderKind::Model;
    QString id;
    QString name;
    QString logo; // asset name in assets/providers, empty = monogram
    QString baseUrl;
    QString modelsPath;   // lists models (also validates the key where it needs auth)
    QString chatPath;     // OpenAI-compatible chat completions endpoint, empty = own API
    QString keyCheckPath; // empty = modelsPath validates the key
    QString keyUrl;       // where the user creates a key
    QString keyPlaceholder;
    AuthStyle auth = AuthStyle::Bearer;
    bool local = false;
    QByteArray keyHeader; // for AuthStyle::Header
    QByteArray checkMethod = "GET";
    QByteArray checkBody; // JSON body for POST key checks
    // The model list needs no key: the key check runs after it, with "model" of checkBody
    // set to a listed model, and only says whether the key is accepted (any answer but
    // 401/403 passes: the request is meant to be rejected before any work).
    bool keyCheckAuthOnly = false;
    bool urlConfigurable = false; // user supplies the base URL (SearXNG, Ollama)
    bool anthropicApi = false;    // speaks the Anthropic Messages API (Anthropic, custom ones)
    bool needsKey() const { return auth != AuthStyle::None; }
};

QList<ProviderSpec> providerSpecs(); // built-in, then the user's own
const ProviderSpec *findProviderSpec(const QString &id);

// The user's own providers ([{id, name, needsKey, api}]): a server that speaks the OpenAI API
// (api "openai", the default) or the Anthropic Messages API (api "anthropic"). The base URL
// (with its /v1 part for OpenAI, without it for Anthropic) and the key are set when connecting.
QJsonArray customProviders();
void setCustomProviders(const QJsonArray &list);
// Adds one and returns its spec id ("custom-…").
QString addCustomProvider(const QString &name, bool needsKey,
                          const QString &api = QStringLiteral("openai"));
void removeCustomProvider(const QString &id);
bool isCustomProvider(const QString &id);
// Whether provider `id` speaks the Anthropic Messages API.
bool speaksAnthropic(const QString &id);

QNetworkRequest authorizedRequest(const ProviderSpec &spec, const QString &path, const QString &key,
                                  const QUrlQuery &query = {}, const QString &baseUrl = {});

// Parses one page of the provider's model list. Only values the API returns are
// filled in; unknown limits stay 0 and are shown as unknown, never guessed.
// `nextCursor` receives the pagination cursor, empty when this was the last page.
QList<ModelInfo> parseModels(const ProviderSpec &spec, const QJsonObject &page,
                             QString *nextCursor);
// Query for the next page given a cursor (provider specific).
QUrlQuery nextPageQuery(const ProviderSpec &spec, const QString &cursor);

// Cache (de)serialisation of fetched model metadata.
QJsonObject modelToJson(const ModelInfo &m);
ModelInfo modelFromJson(const QJsonObject &o);

namespace anthropic {
ModelInfo parseModel(const QJsonObject &m);
}

} // namespace skyrix
