#pragma once

#include <QJsonObject>
#include <QString>

namespace skyrix {

// Token accounting reported by a provider for one model response.
struct Usage {
    qint64 inputTokens = 0;
    qint64 outputTokens = 0;
    qint64 cacheReadTokens = 0;
    qint64 cacheWriteTokens = 0;

    bool operator==(const Usage &) const = default;
};

// The Skyrix event stream: every agent backend (native API providers, Claude Code
// stream-json, Codex app-server, ACP) is translated into these events, and the UI
// consumes only these. IDs are stable within a session so adapters can interleave.
struct AgentEvent {
    enum class Type {
        MessageStart,   // messageId, model
        BlockStart,     // blockIndex, blockKind ("text" | "thinking" | "tool_use" | other raw type)
        TextDelta,      // blockIndex, text
        ThinkingDelta,  // blockIndex, text (may never arrive: thinking display "omitted")
        ToolInputDelta, // blockIndex, toolId, text = raw JSON fragment
        BlockStop,   // blockIndex; for tool_use: toolId, toolName, input (parsed, may be invalid)
        UsageUpdate, // usage (cumulative for this message)
        MessageStop, // stopReason, usage
        Error,       // errorType, text = message, retryable
        // Emitted by the agent loop / CLI adapters, not by API decoders:
        ToolResult, // toolId, text, isError; input = what the tool reported beside its text
                    // (Claude Code's file edits: {type, structuredPatch}, core/EditPatch)
        ToolOutput, // toolId, text = output of the running call so far: a chunk to add, or
                    // (replace) all of it; the ToolResult that follows has the final text
        PermissionRequest,
        FileDiff,
        ContextUpdate,    // usage.inputTokens = context of the latest model call; contextWindow
        TaskSpawned,      // taskId, toolId (the call that started it), text = what it is
        TaskFinished,     // taskId, toolId, text = summary, isError
        TaskOutputFile,   // taskId, toolId, path = file the task writes its output to
        Requesting,       // a model call was sent; nothing has come back yet
        ThinkingProgress, // usage.outputTokens = estimated thinking tokens so far (hidden thinking)
        Retrying,         // a model call failed or stalled and is retried: attempt, maxAttempts,
                          // delayMs, waitedMs (> 0: no response for that long), text = error
        MessageTaken,     // the agent read a message sent into its turn (ProviderStream::steer):
                          // toolId = its id, input.content = what the agent answered before it
        CallUsage,        // a model call an official CLI made, a subagent's too: messageId, model,
                          // usage so far (again when it grows), conversation
    };

    Type type = Type::Error;
    QString messageId;
    QString model;
    int blockIndex = -1;
    QString blockKind;
    QString text;
    QString toolId;
    QString toolName;
    QJsonObject input;
    bool inputValid = true;
    Usage usage;
    QString stopReason; // end_turn | tool_use | max_tokens | refusal | pause_turn | ...
    QString errorType;  // provider error type, e.g. overloaded_error
    bool retryable = false;
    bool isError = false;
    bool replace = false;     // ToolOutput: text is the whole output, not a chunk
    qint64 contextWindow = 0; // ContextUpdate: the model's window as its source reports it
    int attempt = 0;          // Retrying
    int maxAttempts = 0;
    qint64 delayMs = 0;
    qint64 waitedMs = 0;
    QString taskId;       // TaskSpawned, TaskFinished, TaskOutputFile
    QString path;         // TaskOutputFile
    QString conversation; // CallUsage: the CLI's own id of the conversation
};

} // namespace skyrix
