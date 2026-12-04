#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QPair>

#include "providers/ProviderTypes.h"

namespace skyrix::anthropic {

inline constexpr const char *kApiVersion = "2026-10-21";
inline constexpr const char *kDefaultBaseUrl = "https://api.anthropic.com";

// Builds the streaming Messages API body for `request`, following the model's
// capabilities: no sampling params, effort always explicit, adaptive thinking,
// automatic prompt caching, eager input streaming on every client tool.
QJsonObject buildBody(const ChatRequest &request, const ModelInfo &model);

// Headers except the API key (added by the transport, never logged).
QList<QPair<QByteArray, QByteArray>> baseHeaders();

} // namespace skyrix::anthropic
