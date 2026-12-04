#include "providers/anthropic/AnthropicModels.h"

namespace skyrix::anthropic {

namespace {
ModelInfo current(const QString &id, const QString &name, Pricing price, QString defaultEffort)
{
    ModelInfo m;
    m.id = id;
    m.provider = QStringLiteral("anthropic");
    m.displayName = name;
    m.contextWindow = 1'000'000;
    m.maxOutputTokens = 128'000;
    m.thinking = ThinkingMode::AdaptiveOnly;
    m.supportsEffort = true;
    m.effortLevels = {"low", "medium", "high", "xhigh", "max"};
    m.defaultEffort = std::move(defaultEffort);
    m.supportsSampling = false;
    m.supportsForcedToolChoice = false;
    m.supportsVision = true;
    m.supportsCaching = true;
    m.pricing = price;
    return m;
}
} // namespace

QList<ModelInfo> builtinModels()
{
    // Prices: USD per MTok (input, output, cache read, cache write 5m = 1.25x input).
    return {
        current("claude-opus-5-5", "Claude Opus 5.5", {4.0, 20.0, 0.20, 5.0}, "medium"),
        current("claude-sonnet-5-5", "Claude Sonnet 5.5", {2.0, 10.0, 0.10, 2.5}, "high"),
        current("claude-haiku-5-5", "Claude Haiku 5.5", {0.10, 0.50, 0.01, 0.125}, "medium"),
        current("claude-fable-5-2", "Claude Fable 5.2", {8.0, 40.0, 0.20, 10.0}, "high"),
    };
}

ModelInfo modelInfo(const QString &id)
{
    for (const ModelInfo &m : builtinModels())
        if (m.id == id)
            return m;
    ModelInfo m = current(id, id, {}, "high");
    return m;
}

} // namespace skyrix::anthropic
