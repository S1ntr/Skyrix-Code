// SessionManager: the side chat (/sidechat). A session under the current one (parent_id),
// hidden from the sidebar, with a model of its own. It knows the main conversation (as
// text in its system prompt, refreshed every turn) and only reads: questions on the side
// never change the project or interrupt the main agent.

#include "app/SessionManager.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QUuid>

#include "providers/IProvider.h"
#include "providers/ProviderRegistry.h"
#include "tools/ToolRegistry.h"

namespace skyrix {

namespace {
QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

const char *kToSide = "send_to_side_chat";
const char *kToMain = "send_to_main";

// A message to the other chat of a main session / side chat pair. It only hands the
// message over (never waits for an answer: the other agent replies with its own message).
class RelayTool : public ITool {
public:
    using Send = std::function<ToolResult(const ToolContext &, const QString &)>;
    RelayTool(bool toSide, Send send) : m_toSide(toSide), m_send(std::move(send)) {}
    QString name() const override { return QLatin1String(m_toSide ? kToSide : kToMain); }
    QString description() const override
    {
        return m_toSide ? QStringLiteral(
                              "Sends a message to the side chat the user opened next to this "
                              "session (another agent that can read the project). Use it to "
                              "answer or brief it. It does not wait for a reply: the side chat "
                              "answers with a message of its own.")
                        : QStringLiteral(
                              "Sends a message to the main agent of this session, e.g. a finding "
                              "the user asked you to pass on. It does not wait for a reply: the "
                              "main agent reads it after its current step.");
    }
    QJsonObject inputSchema() const override
    {
        return {{"type", "object"},
                {"properties", QJsonObject{{"message", QJsonObject{{"type", "string"}}}}},
                {"required", QJsonArray{"message"}}};
    }
    ToolKind kind() const override { return ToolKind::Read; } // nothing to approve
    QString title(const QJsonObject &input) const override
    {
        return input.value("message").toString().simplified().left(80);
    }
    QString icon() const override { return QStringLiteral("message"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override
    {
        return new ImmediateJob(m_send(ctx, input.value("message").toString().trimmed()), parent);
    }

private:
    bool m_toSide;
    Send m_send;
};
} // namespace

bool SessionManager::isRelayTool(const QString &name)
{
    return name == QLatin1String(kToSide) || name == QLatin1String(kToMain);
}

void SessionManager::installSideTools()
{
    for (const bool toSide : {true, false})
        m_tools->add(std::make_unique<RelayTool>(
            toSide, [this](const ToolContext &ctx, const QString &message) {
                return relay(ctx.sessionId, message);
            }));
}

ToolResult SessionManager::relay(const QString &fromSession, const QString &message)
{
    const auto from = m_store.session(fromSession);
    if (!from)
        return {tr("This session no longer exists."), true, tr("error")};
    const bool fromSide = from->isSide();
    const QString mainId = fromSide ? from->parentId : from->id;
    const QString target = fromSide ? from->parentId : sideIdOf(from->id);
    if (target.isEmpty())
        return {tr("There is no side chat for this session."), true, tr("error")};
    if (message.isEmpty())
        return {tr("The message is empty."), true, tr("error")};
    // Two agents writing to each other stop after a few rounds until the user writes.
    int &hops = m_relayHops[mainId];
    if (hops >= kMaxRelayHops)
        return {tr("Not sent: the two chats have exchanged %1 messages since the user last "
                   "wrote. Wait for the user.")
                    .arg(kMaxRelayHops),
                true, tr("limit")};
    ++hops;
    const QString text =
        (fromSide ? tr("Message from the side chat:") : tr("Message from the main agent:")) +
        QStringLiteral("\n\n") + message;
    // Never into a running turn (between a tool call and its result): after it, in order.
    if (m_runs.contains(target)) {
        m_queues[target].append({newId(), text, {}, fromSide ? "side" : "main"});
        saveQueues();
        if (target == m_currentSession)
            emit queueChanged();
    } else {
        const QString from = fromSide ? QStringLiteral("side") : QStringLiteral("main");
        QTimer::singleShot(0, this, [this, target, text, from] {
            if (m_runs.contains(target)) {
                m_queues[target].append({newId(), text, {}, from});
                saveQueues();
            } else {
                deliver(target, text, {}, from);
            }
            noteSide(target);
        });
    }
    return {fromSide ? tr("Delivered to the main agent. It reads it after its current step; "
                          "do not wait for a reply.")
                     : tr("Delivered to the side chat. It answers with a message of its own; "
                          "do not wait for it."),
            false, tr("sent")};
}

bool SessionManager::sideCommand(const QString &text)
{
    return text == QLatin1String("/sidechat") ||
           (text.startsWith(QLatin1String("/sidechat")) && text.at(9).isSpace());
}

QString SessionManager::sideIdOf(const QString &sessionId) const
{
    const auto child = m_store.childSession(sessionId);
    return child ? child->id : QString();
}

void SessionManager::noteSide(const QString &sessionId)
{
    if (sessionId.isEmpty() || m_currentSession.isEmpty())
        return;
    if (const auto s = m_store.session(sessionId);
        s && s->isSide() && s->parentId == m_currentSession)
        emit sideChanged();
}

QVariantMap SessionManager::side() const
{
    const auto child = m_store.childSession(m_currentSession);
    if (!child)
        return {{"exists", false}, {"available", !m_currentSession.isEmpty()}};
    const auto run = m_runs.constFind(child->id);
    QString modelName = child->model;
    if (m_registry)
        for (const ModelInfo &mi : m_registry->allModels())
            if (mi.id == child->model && !mi.displayName.isEmpty())
                modelName = mi.displayName;
    return {{"exists", true},
            {"available", true},
            {"id", child->id},
            {"model", child->model},
            {"modelName", modelName},
            {"running", run != m_runs.constEnd()},
            {"status", run != m_runs.constEnd() ? run->status : QString()}};
}

QAbstractItemModel *SessionManager::sideTranscript()
{
    const QString id = sideIdOf(m_currentSession);
    return id.isEmpty() ? &m_sideEmpty : transcriptFor(id);
}

bool SessionManager::openSide()
{
    if (m_currentSession.isEmpty())
        return false;
    if (m_store.childSession(m_currentSession))
        return true;
    const auto parent = m_store.session(m_currentSession);
    if (!parent)
        return false;
    const QDateTime now = QDateTime::currentDateTime();
    SessionRecord s;
    s.id = newId();
    s.projectId = parent->projectId;
    s.parentId = parent->id;
    s.title = tr("Side chat");
    // Starts on the main session's model; the side chat's own picker changes only it.
    s.model = parent->model.isEmpty() ? m_model : parent->model;
    s.provider = parent->provider;
    s.effort = parent->effort.isEmpty() ? m_effort : parent->effort;
    s.permission = QStringLiteral("plan"); // reads only
    s.createdAt = now;
    s.updatedAt = now;
    if (!m_store.addSession(s))
        return false;
    transcriptFor(s.id);
    emit sideChanged();
    return true;
}

bool SessionManager::sendSide(const QString &rawText)
{
    const QString text = rawText.trimmed();
    if (text.isEmpty() || !openSide())
        return false;
    const QString id = sideIdOf(m_currentSession);
    m_relayHops.remove(m_currentSession); // the user wrote: the agents may talk again
    if (m_runs.contains(id)) {
        m_queues[id].append({newId(), text, {}});
        saveQueues();
        return true;
    }
    const bool ok = deliver(id, text, {});
    emit sideChanged();
    return ok;
}

void SessionManager::stopSide()
{
    const QString id = sideIdOf(m_currentSession);
    if (id.isEmpty() || !m_runs.contains(id))
        return;
    interrupt(id);
    addNotice(id, tr("Stopped."));
    emit sideChanged();
}

void SessionManager::setSideModel(const QString &modelId)
{
    // Only the side chat's record: the main session keeps its model.
    auto child = m_store.childSession(m_currentSession);
    if (!child || modelId.isEmpty() || child->model == modelId)
        return;
    child->model = modelId;
    child->provider.clear();
    if (IProvider *p = m_registry ? m_registry->providerForModel(modelId) : nullptr)
        child->provider = p->id();
    m_store.updateSession(*child);
    emit sideChanged();
}

void SessionManager::clearSide()
{
    const auto child = m_store.childSession(m_currentSession);
    if (!child)
        return;
    const QString model = child->model;
    if (m_runs.contains(child->id))
        interrupt(child->id);
    m_queues.remove(child->id);
    if (TranscriptModel *t = m_transcripts.take(child->id))
        t->deleteLater();
    m_store.removeSession(child->id);
    if (openSide())
        setSideModel(model);
    emit sideChanged();
}

QString SessionManager::conversationText(const QList<MessageRecord> &messages, qsizetype maxChars)
{
    QStringList parts;
    for (const MessageRecord &m : messages) {
        QStringList blocks;
        for (const auto &v : m.content) {
            const QJsonObject b = v.toObject();
            const QString type = b.value("type").toString();
            if (type == QLatin1String("text") && !b.contains("skyrix_mention") &&
                !b.contains("skyrix_skill"))
                blocks << b.value("text").toString().trimmed();
            else if (type == QLatin1String("tool_use") || type == QLatin1String("skyrix_tool"))
                blocks << QStringLiteral("[used %1 %2]")
                              .arg(b.value("name").toString(),
                                   QString::fromUtf8(QJsonDocument(b.value("input").toObject())
                                                         .toJson(QJsonDocument::Compact))
                                       .left(200));
        }
        const QString text = blocks.join(QLatin1Char('\n')).trimmed();
        if (text.isEmpty())
            continue;
        parts << (m.role == QLatin1String("user") ? QStringLiteral("User: ")
                                                  : QStringLiteral("Agent: ")) +
                     text;
    }
    // The latest part when it is long.
    QString out = parts.join(QStringLiteral("\n\n"));
    if (out.size() > maxChars)
        out = QStringLiteral("[…earlier part left out]\n") + out.right(maxChars);
    return out;
}

QString SessionManager::sidePrompt(const QString &parentId) const
{
    const auto parent = m_store.session(parentId);
    QString prompt = QStringLiteral(
        "You are the side chat of a coding session in Skyrix Code. The user asks you questions "
        "on the side while the main agent works on the task; answer them briefly and "
        "directly. You can read the project (read-only); you never change files or run "
        "commands, and you do not take over the main agent's task. When the user wants the "
        "main agent to know something, send it with send_to_main; messages from the main agent "
        "reach you the same way.");
    prompt +=
        QStringLiteral("\n\nThe main session \"%1\" so far:\n<main_session>\n%2\n</main_session>")
            .arg(parent ? parent->title : QString(),
                 conversationText(m_store.messages(parentId), 60000));
    return prompt;
}

} // namespace skyrix
