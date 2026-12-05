#include "providers/anthropic/AnthropicRequest.h"

#include <QJsonArray>

namespace skyrix::anthropic {

QJsonObject buildBody(const ChatRequest &request, const ModelInfo &model)
{
    QJsonObject body;
    body.insert("model", request.model);
    body.insert("stream", true);
    body.insert("max_tokens",
                qMin(request.maxTokens,
                     model.maxOutputTokens > 0 ? model.maxOutputTokens : request.maxTokens));
    body.insert("messages", request.messages);

    if (!request.system.isEmpty())
        body.insert("system", request.system);

    // Automatic caching: the API places the breakpoint on the last cacheable block.
    if (model.supportsCaching)
        body.insert("cache_control", QJsonObject{{"type", "ephemeral"}});

    // "off": thinking switched off in the composer, where the model allows it.
    const bool off =
        request.effort == QLatin1String("off") && model.thinking == ThinkingMode::AdaptiveOrOff;
    if (off)
        body.insert("thinking", QJsonObject{{"type", "disabled"}});
    else
        switch (model.thinking) {
        case ThinkingMode::AdaptiveOnly:
        case ThinkingMode::AdaptiveOrOff: {
            QJsonObject thinking{{"type", "adaptive"}};
            if (request.showThinking)
                thinking.insert("display", "summarized");
            body.insert("thinking", thinking);
            break;
        }
        case ThinkingMode::Budget:
        case ThinkingMode::None:
            break;
        }

    if (model.supportsEffort && !off) {
        QString effort = request.effort;
        if (!model.effortLevels.contains(effort))
            effort = model.effortLevels.contains("high") ? QStringLiteral("high")
                                                         : model.effortLevels.value(0);
        // Always explicit: some models default to a lower level than the UI shows.
        body.insert("output_config", QJsonObject{{"effort", effort}});
    }

    if (!request.tools.isEmpty()) {
        QJsonArray tools;
        for (const ToolSpec &t : request.tools) {
            tools.append(QJsonObject{{"name", t.name},
                                     {"description", t.description},
                                     {"input_schema", t.inputSchema},
                                     {"eager_input_streaming", true}});
        }
        body.insert("tools", tools);
        // tool_choice left at the default (auto); forced choice is rejected by
        // current models.
    }
    return body;
}

QList<QPair<QByteArray, QByteArray>> baseHeaders()
{
    return {{"content-type", "application/json"},
            {"accept", "text/event-stream"},
            {"anthropic-version", kApiVersion}};
}

} // namespace skyrix::anthropic
