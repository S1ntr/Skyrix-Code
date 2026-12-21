#include "app/ProvidersController.h"

#include "core/SessionStore.h"
#include "providers/openai/ChatCompletions.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlQuery>

#include "core/ModelNames.h"
#include "platform/SecretStore.h"
#include "providers/ProviderConnector.h"
#include "providers/ProviderRegistry.h"
#include "providers/anthropic/AnthropicProvider.h"

namespace skyrix {

std::unique_ptr<IProvider> makeCustomProvider(QNetworkAccessManager *nam, const ProviderSpec &spec)
{
    if (spec.anthropicApi)
        return std::make_unique<anthropic::Provider>(nam, spec.id, spec.name);
    return std::make_unique<openai::CompatProvider>(nam, spec);
}

namespace {
QString keyHint(const QString &key)
{
    const QString k = key.trimmed();
    return k.size() > 8 ? QStringLiteral("…") + k.right(4) : QStringLiteral("…");
}

QString tokensLabel(qint64 n)
{
    if (n <= 0)
        return {};
    if (n >= 1'000'000 && n % 1'000'000 == 0)
        return QStringLiteral("%1M").arg(n / 1'000'000);
    if (n >= 1'000'000)
        return QStringLiteral("%1M").arg(double(n) / 1e6, 0, 'f', 1);
    if (n >= 1000)
        return QStringLiteral("%1k").arg(qRound(double(n) / 1000.0));
    return QString::number(n);
}
} // namespace

ProvidersController::ProvidersController(QNetworkAccessManager *nam, ISecretStore *secrets,
                                         QString dbConnection, ProviderRegistry *registry,
                                         QObject *parent)
    : QObject(parent), m_nam(nam), m_secrets(secrets), m_conn(std::move(dbConnection)),
      m_registry(registry), m_connector(new ProviderConnector(nam, this))
{
}

bool ProvidersController::secureStorageAvailable() const
{
    return m_secrets && m_secrets->available();
}

void ProvidersController::load()
{
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    QSqlQuery q(db);
    if (q.exec("SELECT provider, base_url, key_hint, connected_at FROM provider_state")) {
        while (q.next()) {
            State &s = m_state[q.value(0).toString()];
            s.connected = true;
            s.status = QStringLiteral("connected");
            s.baseUrl = q.value(1).toString();
            s.keyHint = q.value(2).toString();
            s.connectedAt = QDateTime::fromMSecsSinceEpoch(q.value(3).toLongLong());
        }
    }
    QSqlQuery m(db);
    if (m.exec("SELECT provider, json, fetched_at FROM model_cache")) {
        while (m.next()) {
            State &s = m_state[m.value(0).toString()];
            for (const auto &v : QJsonDocument::fromJson(m.value(1).toByteArray()).array())
                s.models.append(modelFromJson(v.toObject()));
            s.fetchedAt = QDateTime::fromMSecsSinceEpoch(m.value(2).toLongLong());
        }
    }
    // DuckDuckGo needs no setup: always available.
    State &ddg = m_state[QStringLiteral("duckduckgo")];
    ddg.connected = true;
    ddg.status = QStringLiteral("connected");

    for (auto it = m_state.begin(); it != m_state.end(); ++it) {
        if (!it->connected)
            continue;
        const ProviderSpec *spec = findProviderSpec(it.key());
        if (!spec)
            continue;
        QString key;
        if (spec->needsKey()) {
            const auto secret = m_secrets->read(secretName(it.key()));
            if (!secret) {
                it->status = QStringLiteral("error");
                it->message = tr("The saved key could not be read. Add it again.");
                continue;
            }
            key = *secret;
        }
        applyToRegistry(it.key(), key);
        if (spec->kind == ProviderKind::Model)
            refresh(it.key());
    }
    emit changed();
}

QList<SearchEndpoint> ProvidersController::searchEndpoints() const
{
    QList<SearchEndpoint> out;
    for (auto it = m_state.constBegin(); it != m_state.constEnd(); ++it) {
        const ProviderSpec *spec = findProviderSpec(it.key());
        if (!spec || spec->kind != ProviderKind::Search || !it->connected)
            continue;
        QString key;
        if (spec->needsKey()) {
            const auto secret = m_secrets ? m_secrets->read(secretName(it.key())) : std::nullopt;
            if (!secret)
                continue;
            key = *secret;
        }
        out.append({it.key(), it->baseUrl, key});
    }
    return out;
}

void ProvidersController::applyToRegistry(const QString &id, const QString &key)
{
    if (!m_registry)
        return;
    if (IProvider *p = m_registry->provider(id)) {
        p->setApiKey(key);
        p->setBaseUrl(m_state.value(id).baseUrl);
        p->setModels(m_state.value(id).models);
    }
}

void ProvidersController::connectProvider(const QString &id, const QString &key,
                                          const QString &baseUrl)
{
    const ProviderSpec *spec = findProviderSpec(id);
    if (!spec)
        return;
    const QString trimmed = key.trimmed();
    State &s = m_state[id];
    if (spec->needsKey() && trimmed.isEmpty()) {
        s.status = QStringLiteral("invalid");
        s.message = tr("Paste an API key first.");
        emit changed();
        return;
    }
    if (spec->needsKey() && !secureStorageAvailable()) {
        s.status = QStringLiteral("error");
        s.message =
            tr("Secure key storage is not available on this system, so the key was not saved.");
        emit changed();
        return;
    }
    if (spec->urlConfigurable && baseUrl.trimmed().isEmpty() && spec->baseUrl.isEmpty()) {
        s.status = QStringLiteral("invalid");
        s.message = tr("Enter the address of your %1 instance.").arg(spec->name);
        emit changed();
        return;
    }
    s.status = QStringLiteral("checking");
    s.message.clear();
    emit changed();

    const QString url = baseUrl.trimmed();
    m_connector->verify(*spec, trimmed, url, [this, id, trimmed, url](const ConnectResult &r) {
        const ProviderSpec *spec = findProviderSpec(id);
        State &s = m_state[id];
        switch (r.status) {
        case ConnectResult::Status::Ok: {
            if (spec->needsKey()) {
                QString err;
                if (!m_secrets->write(secretName(id), trimmed, &err)) {
                    s.status = QStringLiteral("error");
                    s.message = err;
                    emit changed();
                    return;
                }
                s.keyHint = keyHint(trimmed);
            }
            s.connected = true;
            s.status = QStringLiteral("connected");
            s.message.clear();
            s.baseUrl = r.baseUrl.isEmpty() ? url : r.baseUrl;
            s.connectedAt = QDateTime::currentDateTime();
            if (spec->kind == ProviderKind::Model) {
                s.models = r.models;
                s.fetchedAt = QDateTime::currentDateTime();
                persistModels(id);
            }
            persist(id);
            applyToRegistry(id, trimmed);
            emit connected(id);
            break;
        }
        case ConnectResult::Status::InvalidKey:
            s.status = QStringLiteral("invalid");
            s.message = r.message;
            break;
        case ConnectResult::Status::Unreachable:
        case ConnectResult::Status::Error:
            s.status = QStringLiteral("error");
            s.message = r.message;
            break;
        }
        emit changed();
    });
}

void ProvidersController::refresh(const QString &id)
{
    const ProviderSpec *spec = findProviderSpec(id);
    if (!spec || spec->kind != ProviderKind::Model || !m_state.value(id).connected)
        return;
    QString key;
    if (spec->needsKey()) {
        const auto secret = m_secrets->read(secretName(id));
        if (!secret)
            return;
        key = *secret;
    }
    m_connector->fetchModels(
        *spec, key, m_state.value(id).baseUrl, [this, id, key](const ConnectResult &r) {
            State &s = m_state[id];
            if (r.status == ConnectResult::Status::Ok) {
                s.models = r.models;
                s.fetchedAt = QDateTime::currentDateTime();
                s.status = QStringLiteral("connected");
                s.message.clear();
                persistModels(id);
                applyToRegistry(id, key);
            } else if (r.status == ConnectResult::Status::InvalidKey) {
                s.status = QStringLiteral("invalid");
                s.message = tr("The saved key no longer works. %1").arg(r.message);
            } else {
                // Keep the cached list; say it may be stale.
                s.message = tr("Couldn't refresh models: %1").arg(r.message);
            }
            emit changed();
        });
}

void ProvidersController::refreshStale(qint64 maxAgeSecs)
{
    const QDateTime now = QDateTime::currentDateTime();
    for (auto it = m_state.cbegin(); it != m_state.cend(); ++it) {
        const ProviderSpec *spec = findProviderSpec(it.key());
        if (!spec || spec->kind != ProviderKind::Model || !it->connected)
            continue;
        if (it->fetchedAt.isValid() && it->fetchedAt.secsTo(now) < maxAgeSecs)
            continue;
        refresh(it.key());
    }
}

void ProvidersController::startAutoRefresh()
{
    if (m_refreshTimer.isActive())
        return;
    m_refreshTimer.setInterval(3600 * 1000);
    connect(&m_refreshTimer, &QTimer::timeout, this, [this] { refreshStale(); });
    m_refreshTimer.start();
}

void ProvidersController::removeProvider(const QString &id)
{
    const ProviderSpec *spec = findProviderSpec(id);
    if (!spec || id == QLatin1String("duckduckgo"))
        return;
    if (spec->needsKey())
        m_secrets->remove(secretName(id));
    forget(id);
    m_state.remove(id);
    applyToRegistry(id, QString());
    if (isCustomProvider(id)) {
        removeCustomProvider(id);
        SessionStore(m_conn).setSetting(
            QStringLiteral("providers.custom"),
            QString::fromUtf8(QJsonDocument(customProviders()).toJson(QJsonDocument::Compact)));
    }
    emit changed();
}

QString ProvidersController::addCustomProvider(const QString &name, bool needsKey,
                                               const QString &api)
{
    if (name.trimmed().isEmpty())
        return {};
    const QString id = skyrix::addCustomProvider(name, needsKey, api);
    SessionStore(m_conn).setSetting(
        QStringLiteral("providers.custom"),
        QString::fromUtf8(QJsonDocument(customProviders()).toJson(QJsonDocument::Compact)));
    if (m_registry && !m_registry->provider(id))
        if (const ProviderSpec *spec = findProviderSpec(id))
            m_registry->add(makeCustomProvider(m_nam, *spec));
    emit changed();
    return id;
}

void ProvidersController::dismissError(const QString &id)
{
    if (!m_state.contains(id))
        return;
    State &s = m_state[id];
    if (s.connected) {
        s.status = QStringLiteral("connected");
        s.message.clear();
    } else {
        m_state.remove(id);
    }
    emit changed();
}

QString ProvidersController::modelName(const QString &id) const { return modelNameFromId(id); }

QString ProvidersController::providerName(const QString &id) const
{
    if (const ProviderSpec *spec = findProviderSpec(id))
        return spec->name;
    if (IProvider *p = m_registry ? m_registry->provider(id) : nullptr)
        return p->displayName();
    return id;
}

void ProvidersController::persist(const QString &id)
{
    const State &s = m_state.value(id);
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("INSERT OR REPLACE INTO provider_state (provider, base_url, key_hint, connected_at) "
              "VALUES (?, ?, ?, ?)");
    q.addBindValue(id);
    q.addBindValue(s.baseUrl);
    q.addBindValue(s.keyHint);
    q.addBindValue(s.connectedAt.toMSecsSinceEpoch());
    q.exec();
}

void ProvidersController::persistModels(const QString &id)
{
    const State &s = m_state.value(id);
    QJsonArray arr;
    for (const ModelInfo &m : s.models)
        arr.append(modelToJson(m));
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("INSERT OR REPLACE INTO model_cache (provider, json, fetched_at) VALUES (?, ?, ?)");
    q.addBindValue(id);
    q.addBindValue(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    q.addBindValue(s.fetchedAt.toMSecsSinceEpoch());
    q.exec();
}

void ProvidersController::forget(const QString &id)
{
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    QSqlQuery a(db);
    a.prepare("DELETE FROM provider_state WHERE provider = ?");
    a.addBindValue(id);
    a.exec();
    QSqlQuery b(db);
    b.prepare("DELETE FROM model_cache WHERE provider = ?");
    b.addBindValue(id);
    b.exec();
}

QVariantList ProvidersController::providers() const
{
    QVariantList out;
    for (const ProviderSpec &spec : providerSpecs()) {
        const State s = m_state.value(spec.id);
        // Short names stay whole (xAI); otherwise capitals (OpenAI -> OA), else first two letters.
        QString monogram;
        const QString base = spec.name.section(QLatin1Char(' '), 0, 0);
        if (base.size() <= 3) {
            monogram = base;
        } else {
            for (const QChar c : spec.name)
                if (c.isUpper() && monogram.size() < 2)
                    monogram += c;
            if (monogram.size() < 2)
                monogram = base.left(1).toUpper() + base.mid(1, 1);
        }
        out.append(QVariantMap{
            {"id", spec.id},
            {"kind", spec.kind == ProviderKind::Model ? "model" : "search"},
            {"custom", isCustomProvider(spec.id)},
            {"name", spec.name},
            {"logo",
             spec.logo.isEmpty()
                 ? QString()
                 : QStringLiteral("qrc:/qt/qml/Skyrix/assets/providers/%1.svg").arg(spec.logo)},
            {"monogram", monogram},
            {"connected", s.connected},
            {"status", s.status},
            {"message", s.message},
            {"keyHint", s.keyHint},
            {"modelCount", s.models.size()},
            {"fetchedAt", s.fetchedAt.isValid()
                              ? QLocale().toString(s.fetchedAt, QLocale::ShortFormat)
                              : QString()},
            {"keyUrl", spec.keyUrl},
            {"needsKey", spec.needsKey()},
            {"urlConfigurable", spec.urlConfigurable},
            {"baseUrl", s.baseUrl.isEmpty() ? spec.baseUrl : s.baseUrl},
            {"placeholder", spec.keyPlaceholder},
            {"local", spec.local},
            {"builtIn", spec.id == QLatin1String("duckduckgo")},
        });
    }
    return out;
}

QVariantList ProvidersController::models() const
{
    QVariantList out;
    for (const ProviderSpec &spec : providerSpecs()) {
        if (spec.kind != ProviderKind::Model)
            continue;
        const State s = m_state.value(spec.id);
        if (!s.connected)
            continue;
        for (const ModelInfo &m : s.models) {
            out.append(QVariantMap{
                {"id", m.id},
                {"provider", spec.id},
                {"providerName", spec.name},
                {"name", m.displayName},
                {"label", m.id},
                {"mono", true},
                {"contextWindow", m.contextWindow},
                {"maxOutputTokens", m.maxOutputTokens},
                {"context", tokensLabel(m.contextWindow)},
                {"hint", m.displayName != m.id ? m.displayName : QString()},
                {"note", m.note},
                {"efforts", m.supportsEffort ? m.effortLevels : QStringList()},
                {"thinking", thinkingOf(m, spec.id)},
            });
        }
    }
    // Model sources outside the API catalog (subscriptions via official CLIs).
    if (m_registry) {
        for (IProvider *p : m_registry->all()) {
            if (findProviderSpec(p->id()) || !p->isConfigured())
                continue;
            for (const ModelInfo &m : p->models()) {
                out.append(QVariantMap{
                    {"id", m.id},
                    {"provider", p->id()},
                    {"providerName", p->displayName()},
                    {"name", m.displayName},
                    {"label", m.displayName}, // a name ("Opus 5.5"), not an API id
                    {"mono", false},
                    {"contextWindow", m.contextWindow},
                    {"maxOutputTokens", m.maxOutputTokens},
                    {"context", m.contextWindow > 0 ? tokensLabel(m.contextWindow) : QString()},
                    {"hint", QString()},
                    {"note", m.note},
                    {"efforts", m.supportsEffort ? m.effortLevels : QStringList()},
                    {"noEffort", !m.supportsEffort},
                    {"thinking", thinkingOf(m, p->id())},
                });
            }
        }
    }
    return out;
}

QVariantMap ProvidersController::thinkingOf(const ModelInfo &m, const QString &provider)
{
    // Only the Anthropic request sends "thinking: disabled" (models whose API says so).
    const bool off = speaksAnthropic(provider) && m.thinking == ThinkingMode::AdaptiveOrOff;
    QString kind = QStringLiteral("none");
    if (m.supportsEffort && !m.effortLevels.isEmpty())
        kind = QStringLiteral("levels");
    else if (off)
        kind = QStringLiteral("toggle");
    else if (m.thinking == ThinkingMode::AdaptiveOnly || m.thinking == ThinkingMode::AdaptiveOrOff)
        kind = QStringLiteral("fixed");
    return {{"kind", kind}, {"off", off}};
}

} // namespace skyrix
