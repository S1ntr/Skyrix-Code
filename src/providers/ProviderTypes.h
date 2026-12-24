#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <type_traits>

namespace skyrix {

// How a Skyrix tool a CLI called over Skyrix's MCP bridge answers: its text, whether it
// failed, and pictures for the model (image blocks by reference, as ToolResult::images).
class HostToolReply {
public:
    using Fn = std::function<void(const QString &text, bool isError, const QJsonArray &images)>;
    HostToolReply() = default;
    template <typename F, typename = std::enable_if_t<std::is_invocable_v<F, const QString &, bool,
                                                                          const QJsonArray &>>>
    HostToolReply(F fn) : m_fn(std::move(fn)) // NOLINT(google-explicit-constructor)
    {
    }
    void operator()(const QString &text, bool isError, const QJsonArray &images = {}) const
    {
        if (m_fn)
            m_fn(text, isError, images);
    }
    explicit operator bool() const { return bool(m_fn); }

private:
    Fn m_fn;
};

// How a model accepts thinking configuration.
enum class ThinkingMode {
    None,          // no thinking support
    AdaptiveOnly,  // adaptive or omitted; "disabled" and budget_tokens are rejected
    AdaptiveOrOff, // adaptive, or explicitly disabled
    Budget,        // legacy budget_tokens
};

struct Pricing {
    // USD per million tokens.
    double input = 0;
    double output = 0;
    double cacheRead = 0;
    double cacheWrite = 0;
};

struct ModelInfo {
    QString id;
    QString provider;
    QString displayName;
    QString note; // condition shown next to the name, e.g. "Usage credits"
    qint64 contextWindow = 0;
    qint64 maxOutputTokens = 0;
    ThinkingMode thinking = ThinkingMode::None;
    bool supportsEffort = false;
    QStringList effortLevels;      // e.g. low, medium, high, xhigh, max
    bool supportsSampling = false; // temperature/top_p/top_k accepted
    bool supportsForcedToolChoice = false;
    bool supportsVision = false;
    bool visionKnown = false; // the provider says whether it takes pictures (else: try)
    bool supportsCaching = false;
    Pricing pricing;
    bool pricingKnown = false; // only when the provider API reports prices
};

// Provider-neutral tool declaration.
struct ToolSpec {
    QString name;
    QString description;
    QJsonObject inputSchema;
    // Host tools of a CLI source: calls of one response may run side by side (they change
    // nothing the others depend on). Subagents: all of them start at once.
    bool concurrent = false;
};

// One model call. `messages` is the provider-native history (for Anthropic: the
// Messages API array). It is resent verbatim: the agent loop appends whole turns
// and never edits earlier blocks (thinking blocks are bound to the conversation).
struct ChatRequest {
    QString model;
    QString system;
    QJsonArray messages;
    QList<ToolSpec> tools;
    qint64 maxTokens = 64000;
    QString effort = QStringLiteral("high");
    bool showThinking = true; // request summarized thinking for display
    // For CLI model sources: the Skyrix session, its project folder and permission mode.
    QString sessionKey;
    QString workingDirectory;
    QString permissionMode;
    // Where the source takes it (IProvider::takesNote): said to the model after `messages`,
    // but no part of the conversation (a turn that goes on after it was cut off).
    QString note;
    // For CLI model sources: added to the CLI's own system prompt (it ignores `system`).
    QString appendSystem;
    // For CLI model sources: settings the CLI does not read itself (Claude Code's --settings
    // JSON: Skyrix's own hooks), empty when none.
    QByteArray settingsJson;
    // For CLI model sources: MCP servers the CLI does not read itself (Claude Code's
    // --mcp-config JSON: the user's Skyrix servers), empty when none.
    QByteArray mcpConfigJson;
    // For CLI model sources: Skyrix tools the CLI may call (over Skyrix's MCP bridge, as
    // mcp__skyrix__<name>, allowed without a prompt) and how they run; `reply(text, isError)`.
    QList<ToolSpec> hostTools;
    // For CLI model sources: the user's permission rules in the CLI's own terms.
    QStringList allowedTools;
    QStringList disallowedTools;
    // `callId`: the CLI's id of the call where it passes one, else empty.
    std::function<void(const QString &name, const QJsonObject &input, const QString &callId,
                       HostToolReply reply)>
        runHostTool;
};

} // namespace skyrix
