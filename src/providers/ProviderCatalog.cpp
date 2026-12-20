#include "providers/ProviderCatalog.h"

#include <QJsonArray>
#include <QUrl>
#include <QUuid>

#include <map>
#include <memory>

namespace skyrix {

namespace {

QList<ProviderSpec> builtinSpecs();

// The user's providers. Specs are never freed: findProviderSpec hands out pointers to them.
struct Custom {
    QJsonArray list;
    std::map<QString, std::unique_ptr<ProviderSpec>> specs;
};
Custom &custom()
{
    static Custom c;
    return c;
}

const ProviderSpec *customSpec(const QJsonObject &o)
{
    const QString id = o.value("id").toString();
    auto &slot = custom().specs[id];
    if (!slot)
        slot = std::make_unique<ProviderSpec>();
    ProviderSpec &p = *slot;
    p.kind = ProviderKind::Model;
    p.id = id;
    p.name = o.value("name").toString();
    p.anthropicApi = o.value("api").toString() == QLatin1String("anthropic");
    const bool key = o.value("needsKey").toBool();
    if (p.anthropicApi) {
        p.modelsPath = QStringLiteral("/v1/models");
        p.chatPath.clear(); // own provider class, not Chat Completions
        p.auth = key ? AuthStyle::AnthropicKey : AuthStyle::None;
    } else {
        p.modelsPath = QStringLiteral("/models");
        p.chatPath = QStringLiteral("/chat/completions");
        p.auth = key ? AuthStyle::Bearer : AuthStyle::None;
    }
    p.urlConfigurable = true;
    return &p;
}

} // namespace

QJsonArray customProviders() { return custom().list; }

void setCustomProviders(const QJsonArray &list)
{
    custom().list = {};
    for (const auto &v : list) {
        const QJsonObject o = v.toObject();
        if (o.value("id").toString().startsWith(QLatin1String("custom-")) &&
            !o.value("name").toString().trimmed().isEmpty()) {
            custom().list.append(o);
            customSpec(o);
        }
    }
}

QString addCustomProvider(const QString &name, bool needsKey, const QString &api)
{
    const QString id =
        QStringLiteral("custom-") + QUuid::createUuid().toString(QUuid::Id128).left(8);
    const QJsonObject o{
        {"id", id},
        {"name", name.trimmed()},
        {"needsKey", needsKey},
        {"api", api == QLatin1String("anthropic") ? api : QStringLiteral("openai")}};
    custom().list.append(o);
    customSpec(o);
    return id;
}

void removeCustomProvider(const QString &id)
{
    QJsonArray kept;
    for (const auto &v : custom().list)
        if (v.toObject().value("id").toString() != id)
            kept.append(v);
    custom().list = kept;
}

bool isCustomProvider(const QString &id)
{
    for (const auto &v : custom().list)
        if (v.toObject().value("id").toString() == id)
            return true;
    return false;
}

bool speaksAnthropic(const QString &id)
{
    const ProviderSpec *spec = findProviderSpec(id);
    return spec && spec->anthropicApi;
}

QList<ProviderSpec> providerSpecs()
{
    QList<ProviderSpec> s = builtinSpecs();
    for (const auto &v : custom().list)
        s.append(*customSpec(v.toObject()));
    return s;
}

namespace {

QList<ProviderSpec> builtinSpecs()
{
    auto model = [](QString id, QString name, QString logo, QString base, QString models,
                    QString check, QString keyUrl, QString placeholder, AuthStyle auth) {
        ProviderSpec p;
        p.kind = ProviderKind::Model;
        p.id = id;
        p.name = name;
        p.logo = logo;
        p.baseUrl = base;
        p.modelsPath = models;
        p.keyCheckPath = check;
        p.keyUrl = keyUrl;
        p.keyPlaceholder = placeholder;
        p.auth = auth;
        return p;
    };
    QList<ProviderSpec> s;
    s.append(model("anthropic", "Anthropic", "anthropic", "https://api.anthropic.com", "/v1/models",
                   "", "https://console.anthropic.com/settings/keys", "sk-ant-…",
                   AuthStyle::AnthropicKey));
    s.last().anthropicApi = true;
    s.append(model("openai", "OpenAI", "openai", "https://api.openai.com", "/v1/models", "",
                   "https://platform.openai.com/api-keys", "sk-…", AuthStyle::Bearer));
    s.append(model("google", "Google Gemini", "gemini-color",
                   "https://generativelanguage.googleapis.com", "/v1beta/models", "",
                   "https://aistudio.google.com/apikey", "AIza…", AuthStyle::GoogleKey));
    s.append(model("openrouter", "OpenRouter", "openrouter", "https://openrouter.ai",
                   "/api/v1/models", "/api/v1/key", "https://openrouter.ai/settings/keys",
                   "sk-or-…", AuthStyle::Bearer));
    s.append(model("mistral", "Mistral AI", "mistral-color", "https://api.mistral.ai", "/v1/models",
                   "", "https://console.mistral.ai/api-keys", "", AuthStyle::Bearer));
    s.append(model("xai", "xAI", "xai", "https://api.x.ai", "/v1/models", "",
                   "https://console.x.ai", "xai-…", AuthStyle::Bearer));
    s.append(model("deepseek", "DeepSeek", "deepseek-color", "https://api.deepseek.com", "/models",
                   "", "https://platform.deepseek.com/api_keys", "sk-…", AuthStyle::Bearer));
    s.append(model("groq", "Groq", "groq", "https://api.groq.com", "/openai/v1/models", "",
                   "https://console.groq.com/keys", "gsk_…", AuthStyle::Bearer));
    {
        // NVIDIA's API catalog (build.nvidia.com): its model list needs no key, so the key
        // is checked by a request the API authorises before it reads it.
        ProviderSpec n =
            model("nvidia", "NVIDIA NIM", "nvidia-color", "https://integrate.api.nvidia.com",
                  "/v1/models", "/v1/chat/completions",
                  "https://build.nvidia.com/settings/api-keys", "nvapi-…", AuthStyle::Bearer);
        n.checkMethod = "POST";
        n.checkBody = R"({"model":"","messages":[],"max_tokens":1})";
        n.keyCheckAuthOnly = true;
        s.append(n);
    }
    {
        ProviderSpec o = model("ollama", "Ollama", "ollama", "http://127.0.0.1:11434", "/api/tags",
                               "", "https://ollama.com/download", "", AuthStyle::None);
        o.local = true;
        o.urlConfigurable = true;
        s.append(o);
    }
    {
        // LM Studio's local server speaks the OpenAI API (Developer → Start server); its own
        // model list also says the context a loaded model runs with.
        ProviderSpec l =
            model("lmstudio", "LM Studio", "lmstudio", "http://127.0.0.1:1234", "/api/v0/models",
                  "", "https://lmstudio.ai/download", "", AuthStyle::None);
        l.local = true;
        l.urlConfigurable = true;
        s.append(l);
    }

    // OpenAI-compatible chat endpoints (Anthropic and Gemini use their own APIs).
    const QList<QPair<QString, QString>> chatPaths = {
        {"openai", "/v1/chat/completions"},   {"openrouter", "/api/v1/chat/completions"},
        {"mistral", "/v1/chat/completions"},  {"xai", "/v1/chat/completions"},
        {"deepseek", "/chat/completions"},    {"groq", "/openai/v1/chat/completions"},
        {"nvidia", "/v1/chat/completions"},   {"ollama", "/v1/chat/completions"},
        {"lmstudio", "/v1/chat/completions"},
    };
    for (ProviderSpec &p : s)
        for (const auto &c : chatPaths)
            if (p.id == c.first)
                p.chatPath = c.second;

    // Web search. Key checks run one minimal query (counts as one request on paid plans).
    auto search = [](QString id, QString name, QString base, QString check, QByteArray method,
                     QByteArray body, AuthStyle auth, QByteArray header, QString keyUrl) {
        ProviderSpec p;
        p.kind = ProviderKind::Search;
        p.id = id;
        p.name = name;
        p.baseUrl = base;
        p.keyCheckPath = check;
        p.checkMethod = method;
        p.checkBody = body;
        p.auth = auth;
        p.keyHeader = header;
        p.keyUrl = keyUrl;
        return p;
    };
    s.append(search("brave", "Brave Search", "https://api.search.brave.com",
                    "/res/v1/web/search?q=skyrix&count=1", "GET", {}, AuthStyle::Header,
                    "X-Subscription-Token", "https://api-dashboard.search.brave.com/app/keys"));
    s.append(search("tavily", "Tavily", "https://api.tavily.com", "/search", "POST",
                    R"({"query":"skyrix","max_results":1})", AuthStyle::Bearer, {},
                    "https://app.tavily.com/home"));
    s.append(search("exa", "Exa", "https://api.exa.ai", "/search", "POST",
                    R"({"query":"skyrix","numResults":1})", AuthStyle::Header, "x-api-key",
                    "https://dashboard.exa.ai/api-keys"));
    s.append(search("serper", "Serper (Google)", "https://google.serper.dev", "/search", "POST",
                    R"({"q":"skyrix","num":1})", AuthStyle::Header, "X-API-KEY",
                    "https://serper.dev/api-key"));
    {
        ProviderSpec x = search("searxng", "SearXNG", "", "/search?q=skyrix&format=json", "GET", {},
                                AuthStyle::None, {}, "https://docs.searxng.org");
        x.urlConfigurable = true;
        x.local = true;
        s.append(x);
    }
    {
        ProviderSpec d = search("duckduckgo", "DuckDuckGo", "https://html.duckduckgo.com", "",
                                "GET", {}, AuthStyle::None, {}, "");
        s.append(d);
    }
    // Search engines' own marks (a "-color" logo keeps its colours, the others take the theme's).
    const QList<QPair<QString, QString>> searchLogos = {
        {"brave", "brave-color"},     {"tavily", "tavily-color"},
        {"exa", "exa-color"},         {"serper", "google-color"},
        {"searxng", "searxng-color"}, {"duckduckgo", "duckduckgo-color"},
    };
    for (ProviderSpec &p : s)
        for (const auto &l : searchLogos)
            if (p.id == l.first)
                p.logo = l.second;
    return s;
}

} // namespace

const ProviderSpec *findProviderSpec(const QString &id)
{
    static const QList<ProviderSpec> specs = builtinSpecs();
    for (const ProviderSpec &s : specs)
        if (s.id == id)
            return &s;
    if (isCustomProvider(id))
        return custom().specs[id].get();
    return nullptr;
}

QNetworkRequest authorizedRequest(const ProviderSpec &spec, const QString &path, const QString &key,
                                  const QUrlQuery &query, const QString &baseUrl)
{
    QString base = baseUrl.isEmpty() ? spec.baseUrl : baseUrl;
    while (base.endsWith('/'))
        base.chop(1);
    QUrl url(base + path);
    if (!query.isEmpty())
        url.setQuery(query);
    QNetworkRequest req(url);
    req.setRawHeader("accept", "application/json");
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    switch (spec.auth) {
    case AuthStyle::AnthropicKey:
        req.setRawHeader("x-api-key", key.toUtf8());
        req.setRawHeader("anthropic-version", "2026-10-21");
        break;
    case AuthStyle::Bearer:
        req.setRawHeader("authorization", "Bearer " + key.toUtf8());
        break;
    case AuthStyle::GoogleKey:
        req.setRawHeader("x-goog-api-key", key.toUtf8());
        break;
    case AuthStyle::Header:
        req.setRawHeader(spec.keyHeader, key.toUtf8());
        break;
    case AuthStyle::None:
        break;
    }
    req.setTransferTimeout(20000);
    return req;
}

namespace {
bool supported(const QJsonObject &o, const QString &key)
{
    return o.value(key).toObject().value("supported").toBool();
}

// Text-generation models only; the providers' lists also contain embeddings,
// speech and image models that a coding agent cannot use.
bool looksNonChat(const QString &id)
{
    static const char *markers[] = {
        "embedding", "whisper",  "tts",     "dall-e",  "moderation",      "transcribe", "image",
        "audio",     "realtime", "babbage", "davinci", "omni-moderation", "sora"};
    const QString l = id.toLower();
    for (const char *m : markers)
        if (l.contains(QLatin1String(m)))
            return true;
    return false;
}
} // namespace

namespace anthropic {
ModelInfo parseModel(const QJsonObject &m)
{
    ModelInfo info;
    info.id = m.value("id").toString();
    info.provider = QStringLiteral("anthropic");
    info.displayName = m.value("display_name").toString(info.id);
    info.contextWindow = m.value("max_input_tokens").toInteger();
    info.maxOutputTokens = m.value("max_tokens").toInteger();
    const QJsonObject caps = m.value("capabilities").toObject();
    const QJsonObject thinking = caps.value("thinking").toObject();
    const QJsonObject types = thinking.value("types").toObject();
    if (supported(types, "adaptive"))
        info.thinking =
            supported(types, "disabled") ? ThinkingMode::AdaptiveOrOff : ThinkingMode::AdaptiveOnly;
    else if (supported(types, "enabled"))
        info.thinking = ThinkingMode::Budget;
    const QJsonObject effort = caps.value("effort").toObject();
    if (effort.value("supported").toBool()) {
        info.supportsEffort = true;
        for (const char *lvl : {"low", "medium", "high", "xhigh", "max"})
            if (supported(effort, lvl))
                info.effortLevels.append(QString::fromLatin1(lvl));
    }
    info.supportsVision = supported(caps, "image_input");
    info.visionKnown = caps.contains("image_input");
    info.supportsCaching = true; // prompt caching is an API feature on every current model
    return info;
}
} // namespace anthropic

QList<ModelInfo> parseModels(const ProviderSpec &spec, const QJsonObject &page, QString *nextCursor)
{
    QList<ModelInfo> out;
    if (nextCursor)
        nextCursor->clear();

    if (spec.anthropicApi) {
        const QJsonArray data = page.value("data").toArray();
        for (const auto &v : data) {
            out.append(anthropic::parseModel(v.toObject()));
            out.last().provider = spec.id;
        }
        if (nextCursor && page.value("has_more").toBool())
            *nextCursor = page.value("last_id").toString();
        return out;
    }

    if (spec.id == "google") {
        for (const auto &v : page.value("models").toArray()) {
            const QJsonObject m = v.toObject();
            const QJsonArray methods = m.value("supportedGenerationMethods").toArray();
            if (!methods.contains(QJsonValue("generateContent")))
                continue;
            ModelInfo info;
            info.id = m.value("name").toString().remove(QStringLiteral("models/"));
            info.provider = spec.id;
            info.displayName = m.value("displayName").toString(info.id);
            info.contextWindow = m.value("inputTokenLimit").toInteger();
            info.maxOutputTokens = m.value("outputTokenLimit").toInteger();
            info.thinking =
                m.value("thinking").toBool() ? ThinkingMode::AdaptiveOrOff : ThinkingMode::None;
            out.append(info);
        }
        if (nextCursor)
            *nextCursor = page.value("nextPageToken").toString();
        return out;
    }

    if (spec.id == "ollama") {
        for (const auto &v : page.value("models").toArray()) {
            ModelInfo info;
            info.id = v.toObject().value("name").toString();
            info.provider = spec.id;
            info.displayName = info.id;
            out.append(info); // context length requires /api/show per model; left unknown
        }
        return out;
    }

    // OpenAI-compatible shape: { data: [ { id, ... } ] } with provider-specific extras.
    for (const auto &v : page.value("data").toArray()) {
        const QJsonObject m = v.toObject();
        ModelInfo info;
        info.id = m.value("id").toString();
        if (info.id.isEmpty() || looksNonChat(info.id))
            continue;
        info.provider = spec.id;
        info.displayName = m.value("name").toString(info.id);
        if (spec.id == "openrouter") {
            info.contextWindow = m.value("context_length").toInteger();
            info.maxOutputTokens =
                m.value("top_provider").toObject().value("max_completion_tokens").toInteger();
            const QJsonObject pricing = m.value("pricing").toObject();
            // OpenRouter reports USD per token as strings.
            info.pricing.input = pricing.value("prompt").toString().toDouble() * 1e6;
            info.pricing.output = pricing.value("completion").toString().toDouble() * 1e6;
            info.pricing.cacheRead = pricing.value("input_cache_read").toString().toDouble() * 1e6;
            info.pricing.cacheWrite =
                pricing.value("input_cache_write").toString().toDouble() * 1e6;
            info.pricingKnown = true;
            const QJsonArray inputs =
                m.value("architecture").toObject().value("input_modalities").toArray();
            info.visionKnown = !inputs.isEmpty();
            info.supportsVision = inputs.contains(QJsonValue("image"));
            // Reasoning effort only where OpenRouter says the model accepts it.
            if (m.value("supported_parameters").toArray().contains(QJsonValue("reasoning"))) {
                info.supportsEffort = true;
                info.effortLevels = {QStringLiteral("low"), QStringLiteral("medium"),
                                     QStringLiteral("high")};
            }
        } else if (spec.id == "lmstudio") {
            const QString type = m.value("type").toString();
            if (type == QLatin1String("embeddings"))
                continue;
            // The context it was loaded with (the model's maximum is often far more than
            // the machine runs it with); unknown while it is not loaded.
            info.contextWindow = m.value("loaded_context_length").toInteger();
            if (!type.isEmpty()) {
                info.visionKnown = true;
                info.supportsVision = type == QLatin1String("vlm");
            }
        } else if (spec.id == "nvidia") {
            // Only some models say it; the list also has models of other APIs (embeddings,
            // rerankers, its own endpoints), which say which ones they serve.
            if (m.contains("supported_endpoints") &&
                !m.value("supported_endpoints")
                     .toArray()
                     .contains(QJsonValue("/v1/chat/completions")))
                continue;
            info.contextWindow = m.value("context_window").toInteger();
            if (m.contains("model_type")) {
                info.visionKnown = true;
                info.supportsVision = m.value("model_type").toString() == QLatin1String("vlm");
            }
        } else if (spec.id == "groq") {
            info.contextWindow = m.value("context_window").toInteger();
            info.maxOutputTokens = m.value("max_completion_tokens").toInteger();
        } else if (spec.id == "mistral") {
            info.contextWindow = m.value("max_context_length").toInteger();
            const QJsonObject caps = m.value("capabilities").toObject();
            info.visionKnown = caps.contains("vision");
            info.supportsVision = caps.value("vision").toBool();
        }
        out.append(info);
    }
    return out;
}

QJsonObject modelToJson(const ModelInfo &m)
{
    QJsonArray efforts;
    for (const QString &e : m.effortLevels)
        efforts.append(e);
    return {{"id", m.id},
            {"provider", m.provider},
            {"displayName", m.displayName},
            {"contextWindow", m.contextWindow},
            {"maxOutputTokens", m.maxOutputTokens},
            {"thinking", int(m.thinking)},
            {"supportsEffort", m.supportsEffort},
            {"effortLevels", efforts},
            {"supportsVision", m.supportsVision},
            {"visionKnown", m.visionKnown},
            {"supportsCaching", m.supportsCaching},
            {"pricingKnown", m.pricingKnown},
            {"priceIn", m.pricing.input},
            {"priceOut", m.pricing.output},
            {"priceCacheRead", m.pricing.cacheRead},
            {"priceCacheWrite", m.pricing.cacheWrite}};
}

ModelInfo modelFromJson(const QJsonObject &o)
{
    ModelInfo m;
    m.id = o.value("id").toString();
    m.provider = o.value("provider").toString();
    m.displayName = o.value("displayName").toString();
    m.contextWindow = o.value("contextWindow").toInteger();
    m.maxOutputTokens = o.value("maxOutputTokens").toInteger();
    m.thinking = ThinkingMode(o.value("thinking").toInt());
    m.supportsEffort = o.value("supportsEffort").toBool();
    for (const auto &e : o.value("effortLevels").toArray())
        m.effortLevels.append(e.toString());
    m.supportsVision = o.value("supportsVision").toBool();
    m.visionKnown = o.value("visionKnown").toBool();
    m.supportsCaching = o.value("supportsCaching").toBool();
    m.pricingKnown = o.value("pricingKnown").toBool();
    m.pricing = {o.value("priceIn").toDouble(), o.value("priceOut").toDouble(),
                 o.value("priceCacheRead").toDouble(), o.value("priceCacheWrite").toDouble()};
    return m;
}

QUrlQuery nextPageQuery(const ProviderSpec &spec, const QString &cursor)
{
    QUrlQuery q;
    if (spec.anthropicApi) {
        q.addQueryItem("limit", "1000");
        if (!cursor.isEmpty())
            q.addQueryItem("after_id", cursor);
    } else if (spec.id == "google") {
        q.addQueryItem("pageSize", "1000");
        if (!cursor.isEmpty())
            q.addQueryItem("pageToken", cursor);
    }
    return q;
}

} // namespace skyrix
