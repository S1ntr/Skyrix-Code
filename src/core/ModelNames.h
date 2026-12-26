#pragma once

#include <QString>

namespace skyrix {

// The company behind a model or a model source, for its logo next to the name.
struct ModelVendor {
    QString id;       // "anthropic", "openai", … ; empty when unknown
    QString name;     // "Anthropic"
    QString logo;     // file name in assets/providers without ".svg", empty = no licensed mark
    QString monogram; // fallback mark ("OA")
};

// Who made `model` (an id as a provider reports it, "vendor/model" from routers, or a
// Claude plan alias "sub:claude:opus"); when the id says nothing, who runs `provider`.
ModelVendor modelVendor(const QString &provider, const QString &model = {});

// A readable name derived from a model id, for models the provider gave no name for
// (e.g. usage recorded with an id): "claude-opus-4-1-20250805" -> "Claude Opus 4.1",
// "gpt-4o-mini" -> "GPT-4o mini", "gemini-2.5-pro" -> "Gemini 2.5 Pro".
QString modelNameFromId(const QString &model);

// A model's name in the usage statistics: `reported` as its source names it (may be empty),
// written one way for every spelling of the id. Anthropic's models tell the plan from the API:
// "Claude Opus 5.5" on a subscription, "Opus 5.5" with an API key.
QString usageModelName(const QString &model, const QString &reported, bool plan);

// Short mark for a name: a short single word stays whole ("xAI"), else its capitals ("OpenAI" ->
// "OA"), else the first two letters.
QString monogramOf(const QString &name);

} // namespace skyrix
