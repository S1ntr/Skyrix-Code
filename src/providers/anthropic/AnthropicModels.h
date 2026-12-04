#pragma once

#include "providers/ProviderTypes.h"

namespace skyrix::anthropic {

// Built-in capability table for Claude models (fallback when GET /v1/models is
// unavailable). Request rules are read from here, never from model-id matching.
QList<ModelInfo> builtinModels();
// Unknown ids get conservative current-generation defaults.
ModelInfo modelInfo(const QString &id);

} // namespace skyrix::anthropic
