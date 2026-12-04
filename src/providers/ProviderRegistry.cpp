#include "providers/ProviderRegistry.h"

namespace skyrix {

void ProviderRegistry::add(std::unique_ptr<IProvider> provider)
{
    if (!provider || this->provider(provider->id()))
        return;
    m_providers.push_back(std::move(provider));
}

IProvider *ProviderRegistry::provider(const QString &id) const
{
    for (const auto &p : m_providers)
        if (p->id() == id)
            return p.get();
    return nullptr;
}

IProvider *ProviderRegistry::providerForModel(const QString &modelId) const
{
    for (const auto &p : m_providers)
        for (const ModelInfo &m : p->models())
            if (m.id == modelId)
                return p.get();
    return nullptr;
}

QList<IProvider *> ProviderRegistry::all() const
{
    QList<IProvider *> out;
    for (const auto &p : m_providers)
        out.append(p.get());
    return out;
}

QList<ModelInfo> ProviderRegistry::allModels() const
{
    QList<ModelInfo> out;
    for (const auto &p : m_providers)
        out += p->models();
    return out;
}

} // namespace skyrix
