#pragma once

#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QVariantMap>

#include <functional>

#include "agent/AgentEvent.h"
#include "providers/ProviderTypes.h"

namespace skyrix {

// One in-flight model call. Emits Skyrix events, then exactly one finished().
class ProviderStream : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void cancel() = 0;
    // Answers a PermissionRequest event that carries a toolId (CLI sources whose
    // prompts Skyrix answers). Others ignore it.
    virtual void answerPermission(const QString &requestId, bool allow, const QString &message)
    {
        Q_UNUSED(requestId);
        Q_UNUSED(allow);
        Q_UNUSED(message);
    }
    // Work the agent left running in the background (a build, a dev server) outlives the
    // turn when the user writes again. keepsBackgroundWork: such work runs now.
    // waitingForBackground: the agent has answered and only waits for it. yieldTurn ends
    // the turn now (completed when it only waited, stopped otherwise) and keeps the work
    // for the session's next turn; without such work it is cancel().
    virtual bool keepsBackgroundWork() const { return false; }
    virtual bool waitingForBackground() const { return false; }
    virtual void yieldTurn() { cancel(); }
    // Stops one background task the agent started (id as in TaskSpawned); false = unknown.
    virtual bool stopTask(const QString &taskId)
    {
        Q_UNUSED(taskId);
        return false;
    }

    // A message of the user for the turn that runs now: the agent reads it at its next step,
    // the turn goes on. What the agent waits for (a command) moves to the background and runs
    // to its end there. `content`: the message's blocks as buildHistory() sends them. Taken:
    // a MessageTaken event with `id` (a UUID) comes when the agent reads it; until then the
    // message is not part of the conversation. false = this source cannot (or not now).
    virtual bool steer(const QString &id, const QJsonArray &content)
    {
        Q_UNUSED(id);
        Q_UNUSED(content);
        return false;
    }
    // The subscription account the turn runs on; empty where there is none.
    virtual QString accountId() const { return {}; }

signals:
    void event(const skyrix::AgentEvent &event);
    // ok: the response completed. assistantContent: provider-native assistant turn
    // to append to history (empty when !ok — partial turns are never resent).
    void finished(bool ok, const QJsonArray &assistantContent, const QString &stopReason);
};

class IProvider {
public:
    virtual ~IProvider() = default;
    virtual QString id() const = 0;
    virtual QString displayName() const = 0;
    virtual QList<ModelInfo> models() const = 0;
    virtual bool isConfigured() const = 0;
    virtual void setApiKey(const QString &key) = 0;
    // Model metadata as last fetched from the provider API (Settings → Providers).
    virtual void setModels(QList<ModelInfo> models) = 0;
    // Empty = the provider's default endpoint.
    virtual void setBaseUrl(const QString &url) = 0;
    virtual ProviderStream *stream(const ChatRequest &request, QObject *parent) = 0;
    // The model source runs its own tools (an official CLI): Skyrix sends none and
    // only shows the calls it reports.
    virtual bool runsOwnTools() const { return false; }
    // The model runs on the user's own machine or network (Ollama, LM Studio, a server on
    // the LAN): it can be slow to read a long prompt, and nothing arrives meanwhile.
    virtual bool isLocal() const { return false; }
    // Such a source can also call Skyrix's own tools (side chat, browser, language servers,
    // subagents) over Skyrix's MCP bridge.
    virtual bool acceptsHostTools() const { return false; }
    // It takes ChatRequest::note; others get it as a last message of the user.
    virtual bool takesNote() const { return false; }
    // What fills a conversation's context, as the source itself counts it (an official
    // CLI over its control protocol: no turn, no quota). `done` gets the breakdown (see
    // claudecli::ContextProbe::detailFrom), empty when it failed; called on `context`'s
    // thread and never after `context` is gone. false = this source cannot tell.
    virtual bool probeContext(const QString & /*sessionKey*/, const QString & /*model*/,
                              const QString & /*workingDir*/, QObject * /*context*/,
                              std::function<void(const QVariantMap &)> /*done*/)
    {
        return false;
    }
    // Cheap authenticated call; callback(ok, message).
    virtual void testConnection(std::function<void(bool, QString)> done) = 0;
};

} // namespace skyrix
