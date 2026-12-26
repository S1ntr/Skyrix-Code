// Compaction of a session's context: SessionManager members, kept apart from the
// agent loop. A summary request runs like a turn (Stop cancels it, the queue waits);
// its result is stored as a boundary row and the history starts from there.

#include "app/SessionManager.h"

#include "core/Attachments.h"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>

#include "providers/IProvider.h"
#include "providers/ProviderRegistry.h"

namespace skyrix {

namespace {

QString summaryPrompt(const QString &instructions)
{
    QString p = QStringLiteral(
        "The conversation is getting too long for the context window. Write a summary of "
        "everything above that lets the work continue without it. Do not call any tools; "
        "reply with the summary only, in Markdown, with these sections:\n"
        "1. Requests and intent: what the user asked for, in their words where it matters.\n"
        "2. Decisions and constraints: technical choices, rules and preferences given.\n"
        "3. Files: every file read, created or changed, with its path and why it matters "
        "(key snippets only where the exact code is needed).\n"
        "4. Errors and fixes: problems hit and how they were solved.\n"
        "5. Current state: what is done, what is in progress, and the exact next step.\n"
        "6. Skills: the skills loaded with the `skill` tool that the work still follows "
        "(by name), so they can be loaded again.");
    if (!instructions.trimmed().isEmpty())
        p += QStringLiteral("\n\nFocus of this summary (from the user): ") + instructions.trimmed();
    return p;
}

QString boundaryText(const QString &summary, bool continuing)
{
    return QStringLiteral("This conversation continues from an earlier part that was "
                          "summarised to save context. Summary of the earlier part:\n\n") +
           summary +
           (continuing ? QStringLiteral("\n\nContinue with the work from where it was left.")
                       : QString());
}

} // namespace

QString SessionManager::compactSummaryOf(const MessageRecord &m)
{
    for (const auto &b : m.content) {
        const QJsonObject o = b.toObject();
        if (o.contains(QLatin1String("skyrix_compact")))
            return o.value("skyrix_summary").toString();
    }
    return {};
}

qint64 SessionManager::estimateTokens(const QJsonArray &messages, const QString &system)
{
    // Serialized JSON over-counts a little (keys, escapes): compaction comes early
    // rather than late. Pictures count as what the API charges, not their base64 size.
    qint64 pictureBytes = 0;
    qint64 pictures = 0;
    for (const auto &m : messages)
        for (const auto &b : m.toObject().value("content").toArray())
            mapPictures(b.toObject(), [&](const QJsonObject &img) { // tool results' too
                pictureBytes += img.value("source").toObject().value("data").toString().size();
                ++pictures;
                return img;
            });
    return (QJsonDocument(messages).toJson(QJsonDocument::Compact).size() - pictureBytes +
            system.toUtf8().size()) /
               4 +
           pictures * kImageTokenEstimate;
}

qint64 SessionManager::compactReserve(qint64 window, qint64 maxOutputTokens)
{
    // Room for the answer (the model's output budget), never less than a tenth of the
    // window and never more than 30 %: 200k window with 64k output → compacts at 70 %, 1M → 90 %.
    return std::clamp(maxOutputTokens, window / 10, window * 3 / 10);
}

QVariantMap SessionManager::contextInfo() const
{
    const qint64 window = contextWindow();
    qint64 maxOut = ChatRequest{}.maxTokens;
    IProvider *provider = m_registry ? m_registry->providerForModel(m_model) : nullptr;
    QString modelName; // the name people know it by, never the internal id
    if (provider)
        for (const ModelInfo &mi : provider->models()) {
            if (mi.id != m_model)
                continue;
            modelName = mi.displayName;
            if (mi.maxOutputTokens > 0)
                maxOut = std::min<qint64>(maxOut, mi.maxOutputTokens);
        }
    // Official CLI sources keep their own context: no compaction from here.
    const bool own = provider && provider->runsOwnTools();
    const bool canCompact = !m_currentSession.isEmpty() && !m_runs.contains(m_currentSession) &&
                            provider && provider->isConfigured() && !own && contextTokens() > 0;
    return {{"tokens", contextTokens()},
            {"estimated", contextEstimated()}, // counted here from the conversation
            {"window", window},
            {"autoCompactAt", window > 0 && !own ? window - compactReserve(window, maxOut) : 0},
            {"canCompact", canCompact},
            {"ownContext", own},
            {"running", m_runs.contains(m_currentSession)},
            {"model", m_model},
            {"modelName", modelName},
            {"source", provider ? provider->displayName() : QString()},
            // Only while it still describes this model's context.
            {"detail", m_contextDetail.value(m_currentSession).value("forModel") == m_model
                           ? m_contextDetail.value(m_currentSession)
                           : QVariantMap()}};
}

void SessionManager::refreshContextDetail()
{
    const QString id = m_currentSession;
    if (id.isEmpty() || m_runs.contains(id) || m_contextProbing.contains(id) || !m_registry)
        return;
    const qint64 tokens = contextTokens();
    const QVariantMap &cached = m_contextDetail.value(id);
    if (!cached.isEmpty() && cached.value("forModel") == m_model &&
        cached.value("forTokens").toLongLong() == tokens)
        return; // nothing new since it was counted
    const auto session = m_store.session(id);
    auto proj = session ? project(session->projectId) : std::nullopt;
    IProvider *provider = m_registry->providerForModel(m_model);
    if (!proj || !provider)
        return;
    proj->path = rootOf(id);
    const QString model = m_model;
    m_contextProbing.insert(id);
    const bool asked = provider->probeContext(id, model, proj->path, this,
                                              [this, id, model, tokens](const QVariantMap &detail) {
                                                  m_contextProbing.remove(id);
                                                  if (detail.isEmpty())
                                                      return;
                                                  QVariantMap d = detail;
                                                  d.insert("forModel", model);
                                                  d.insert("forTokens", tokens);
                                                  d.insert("at", QDateTime::currentDateTime());
                                                  m_contextDetail.insert(id, d);
                                                  if (id == m_currentSession)
                                                      emit contextChanged();
                                              });
    if (!asked)
        m_contextProbing.remove(id);
}

bool SessionManager::compactCommand(const QString &text)
{
    const QString t = text.trimmed();
    return t == QLatin1String("/compact") ||
           (t.startsWith(QLatin1String("/compact")) && t.at(8).isSpace());
}

bool SessionManager::compact(const QString &instructions)
{
    return compactSession(m_currentSession, instructions);
}

bool SessionManager::compactSession(const QString &id, const QString &instructions)
{
    if (id.isEmpty() || m_runs.contains(id))
        return false;
    const auto session = m_store.session(id);
    auto proj = session ? project(session->projectId) : std::nullopt;
    if (!session || !proj || !m_registry)
        return false;
    proj->path = rootOf(id);
    const QString model = session->model.isEmpty() ? m_model : session->model;
    IProvider *provider = nullptr;
    if (!session->provider.isEmpty())
        provider = m_registry->provider(session->provider);
    if (!provider)
        provider = m_registry->providerForModel(model);
    if (!provider || !provider->isConfigured() || provider->runsOwnTools())
        return false;
    const QList<MessageRecord> since = sinceCompaction(m_store.messages(id));
    // Something to summarise: more than a summary of its own.
    if (since.isEmpty() || (since.size() == 1 && isCompactBoundary(since.first())))
        return false;

    const QString mode =
        session->permission.isEmpty() ? m_permission : effectiveMode(session->permission);
    ChatRequest base;
    base.model = model;
    base.system = systemPrompt(*proj, mode);
    base.effort = session->effort.isEmpty() ? m_effort : session->effort;
    base.tools = toolSpecs(proj->path, mode);
    base.sessionKey = id;
    base.workingDirectory = QDir::cleanPath(proj->path);
    base.permissionMode = mode;
    for (const ModelInfo &mi : provider->models())
        if (mi.id == model && mi.maxOutputTokens > 0)
            base.maxTokens = std::min<qint64>(base.maxTokens, mi.maxOutputTokens);
    return startCompaction(id, provider, base, since, 0, instructions, false);
}

bool SessionManager::startCompaction(const QString &sessionId, IProvider *provider,
                                     const ChatRequest &base, const QList<MessageRecord> &source,
                                     int keepFrom, const QString &instructions, bool continueTurn)
{
    MessageRecord ask;
    ask.sessionId = sessionId;
    ask.role = QStringLiteral("user");
    ask.content = QJsonArray{QJsonObject{{"type", "text"}, {"text", summaryPrompt(instructions)}}};
    QList<MessageRecord> rows = source;
    rows << ask;

    ChatRequest req = base;
    // The tools stay declared: providers reject tool calls in the history otherwise.
    req.messages = buildHistory(rows, provider->id());

    Run &run = m_runs[sessionId];
    run.stream.clear();
    run.rows.clear();
    run.usage = {};
    run.callsCounted = false;
    run.sawError = false;
    run.inTools = false;
    run.model = base.model;
    run.provider = provider->id();
    run.status = tr("Compacting the conversation");
    run.mode = base.permissionMode;
    run.cliTools = false;
    run.compacting = true;
    run.continueAfterCompact = continueTurn;
    run.keepFrom = keepFrom;
    run.awaitingModel = true;
    run.heard.start();
    startCall(run, provider, req);

    ProviderStream *stream = provider->stream(req, this);
    run.stream = stream;
    connect(stream, &ProviderStream::event, this, [this, sessionId](const AgentEvent &e) {
        auto it = m_runs.find(sessionId);
        if (it == m_runs.end() || !it->compacting)
            return;
        if (e.type == AgentEvent::Type::CallUsage) {
            recordCall(sessionId, *it, e);
            return;
        }
        it->heard.start();
        trackCall(*it, e);
        if (e.type == AgentEvent::Type::UsageUpdate || e.type == AgentEvent::Type::MessageStop)
            it->usage = e.usage;
    });
    connect(stream, &ProviderStream::finished, this,
            [this, sessionId, stream](bool ok, const QJsonArray &content, const QString &) {
                finishCompaction(sessionId, ok, content);
                stream->deleteLater();
            });
    rebuildProjects();
    if (sessionId == m_currentSession)
        emit runningChanged();
    return true;
}

void SessionManager::finishCompaction(const QString &sessionId, bool ok, const QJsonArray &content)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end() || !it->compacting)
        return;
    recordUsage(sessionId, *it);         // real spend; the context figure resets below
    const bool cancelled = it->sawError; // interrupt() marks a stop before cancelling
    const bool continueTurn = it->continueAfterCompact;
    const int keepFrom = it->keepFrom;

    QString summary;
    bool toolCall = false;
    for (const auto &b : content) {
        const QJsonObject o = b.toObject();
        if (o.value("type").toString() == QLatin1String("text"))
            summary += o.value("text").toString();
        else if (o.value("type").toString() == QLatin1String("tool_use"))
            toolCall = true;
    }
    summary = summary.trimmed();
    const bool good = ok && !cancelled && !toolCall && !summary.isEmpty();

    it->compacting = false;
    it->continueAfterCompact = false;
    it->keepFrom = 0;

    if (good) {
        MessageRecord b;
        b.sessionId = sessionId;
        b.role = QStringLiteral("user");
        QJsonObject block{{"type", "text"},
                          {"text", boundaryText(summary, continueTurn && keepFrom == 0)},
                          {"skyrix_compact", true},
                          {"skyrix_summary", summary}};
        if (keepFrom > 0)
            block.insert("skyrix_keep_from", keepFrom);
        b.content = QJsonArray{block};
        TranscriptModel *transcript = transcriptFor(sessionId); // before: no second row
        m_store.appendMessage(b);
        transcript->append({QStringLiteral("compact"), summary});
        m_compactedAt.insert(sessionId,
                             estimateTokens(buildHistory(m_store.messages(sessionId)), {}));
        if (sessionId == m_currentSession)
            emit contextChanged();
    }

    if (continueTurn && !cancelled) {
        // Automatic: the request goes on, from the summary or (failure) with the full history.
        if (!good)
            addNotice(sessionId,
                      tr("The conversation could not be compacted; continuing without it."));
        startTurn(sessionId, false);
        return;
    }
    m_runs.erase(it);
    runEnded(sessionId);
    if (!good && !cancelled)
        addError(sessionId, tr("Compaction failed"),
                 tr("The conversation was not changed. Try again, or continue as it is."));
    touch(sessionId);
    if (sessionId == m_currentSession)
        emit runningChanged();
    if (good && !m_queues.value(sessionId).isEmpty())
        QTimer::singleShot(0, this, [this, sessionId] { drainQueue(sessionId); });
}

} // namespace skyrix

// --- Skills ------------------------------------------------------------------------

#include "tools/SkillTool.h"

namespace skyrix {

void SessionManager::setSkills(SkillCatalog *skills)
{
    m_skills = skills;
    if (skills && !m_tools->find(QStringLiteral("skill")))
        m_tools->add(std::make_unique<SkillTool>([this] { return m_skills; }));
}

} // namespace skyrix
