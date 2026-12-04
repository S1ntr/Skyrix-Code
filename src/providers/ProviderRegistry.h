#pragma once

#include <QList>
#include <QString>

#include <memory>
#include <vector>

#include "providers/IProvider.h"

namespace skyrix {

// Owns the configured providers and resolves a model id to its provider.
class ProviderRegistry {
public:
    void add(std::unique_ptr<IProvider> provider);
    IProvider *provider(const QString &id) const;
    // First provider that lists the model (exact id match).
    IProvider *providerForModel(const QString &modelId) const;
    QList<IProvider *> all() const;
    QList<ModelInfo> allModels() const;

private:
    std::vector<std::unique_ptr<IProvider>> m_providers;
};

} // namespace skyrix
