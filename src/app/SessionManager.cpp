#include "app/SessionManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QLocale>
#include <QUrl>
#include <QUuid>

#include "app/StatsController.h"
#include "providers/IProvider.h"
#include "providers/ProviderRegistry.h"

namespace skyrix {

namespace {

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

QJsonArray textContent(const QString &text)
{
    return QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}};
}

QString friendlyTitle(const QString &type)
{
    if (type == QLatin1String("authentication_error") || type == QLatin1String("permission_error"))
        return QObject::tr("API key rejected");
    if (type == QLatin1String("overloaded_error"))
        return QObject::tr("Provider overloaded");
    if (type == QLatin1String("rate_limit_error"))
        return QObject::tr("Rate limited");
    if (type == QLatin1String("connection") || type == QLatin1String("timeout"))
        return QObject::tr("Connection problem");
    return QObject::tr("Request failed");
}

QString friendlyError(const QString &type, const QString &message)
{
    if (type == QLatin1String("authentication_error"))
        return QObject::tr("The provider rejected the API key. Check it in Settings → Providers.");
    if (type == QLatin1String("overloaded_error"))
        return QObject::tr("The provider is overloaded right now. Try again in a moment.");
    if (type == QLatin1String("rate_limit_error"))
        return QObject::tr("Rate limit reached. Wait a moment, then retry.");
    return message.isEmpty() ? QObject::tr("The request failed.") : message;
}

} // namespace

SessionManager::SessionManager(QString dbConnection, ProviderRegistry *registry,
                               StatsController *stats, QObject *parent)
    : QObject(parent), m_store(std::move(dbConnection)), m_registry(registry), m_stats(stats)
{
    m_model = m_store.setting(QStringLiteral("run.model"));
    m_effort = m_store.setting(QStringLiteral("run.effort"), m_effort);
    m_permission = m_store.setting(QStringLiteral("run.permission"), m_permission);
    const QList<ProjectRecord> projects = m_store.projects();
    const QString last = m_store.setting(QStringLiteral("ui.project"));
    for (const ProjectRecord &p : projects)
        if (p.id == last)
            m_currentProject = p.id;
    if (m_currentProject.isEmpty() && !projects.isEmpty())
        m_currentProject = projects.first().id;
    rebuildProjects();

    // Relative times in the sidebar ("5m", "2h") stay current.
    m_clock.setInterval(60 * 1000);
    connect(&m_clock, &QTimer::timeout, this, &SessionManager::rebuildProjects);
    connect(this, &SessionManager::currentChanged, this, &SessionManager::queueChanged);
    m_clock.start();
}

SessionManager::~SessionManager()
{
    for (auto it = m_runs.begin(); it != m_runs.end(); ++it)
        if (it->stream)
            it->stream->disconnect(this);
}

// --- Static helpers ----------------------------------------------------------

QString SessionManager::relativeTime(const QDateTime &t, const QDateTime &now)
{
    const qint64 secs = t.secsTo(now);
    if (secs < 60)
        return tr("now");
    if (secs < 3600)
        return QStringLiteral("%1m").arg(secs / 60);
    if (secs < qint64(24) * 3600)
        return QStringLiteral("%1h").arg(secs / 3600);
    const QLocale en(QLocale::English);
    if (t.date().daysTo(now.date()) < 7)
        return en.toString(t.date(), QStringLiteral("ddd"));
    if (t.date().year() == now.date().year())
        return en.toString(t.date(), QStringLiteral("d MMM"));
    return en.toString(t.date(), QStringLiteral("d MMM yyyy"));
}

QString SessionManager::readBranch(const QString &projectPath)
{
    QString gitDir = projectPath + QStringLiteral("/.git");
    const QFileInfo gi(gitDir);
    if (gi.isFile()) { // worktree / submodule: "gitdir: <path>"
        QFile f(gitDir);
        if (!f.open(QIODevice::ReadOnly))
            return {};
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (!line.startsWith(QLatin1String("gitdir:")))
            return {};
        gitDir = line.mid(7).trimmed();
        if (QFileInfo(gitDir).isRelative())
            gitDir = projectPath + QLatin1Char('/') + gitDir;
    } else if (!gi.isDir()) {
        return {};
    }
    QFile head(gitDir + QStringLiteral("/HEAD"));
    if (!head.open(QIODevice::ReadOnly))
        return {};
    const QString ref = QString::fromUtf8(head.readLine()).trimmed();
    if (ref.startsWith(QLatin1String("ref: refs/heads/")))
        return ref.mid(16);
    if (ref.startsWith(QLatin1String("ref: ")))
        return ref.mid(5);
    return ref.left(7); // detached HEAD
}

QString SessionManager::titleFrom(const QString &text)
{
    QString line;
    for (const QString &l : text.split(QLatin1Char('\n'))) {
        line = l.trimmed();
        if (!line.isEmpty())
            break;
    }
    line = line.simplified();
    constexpr int kMax = 60;
    if (line.size() > kMax) {
        line = line.left(kMax);
        const qsizetype space = line.lastIndexOf(QLatin1Char(' '));
        if (space > kMax / 2)
            line = line.left(space);
        line += QChar(0x2026);
    }
    return line.isEmpty() ? tr("Untitled session") : line;
}

QJsonArray SessionManager::buildHistory(const QList<MessageRecord> &messages,
                                        const QString &targetProvider)
{
    QJsonArray out;
    for (const MessageRecord &stored : messages) {
        MessageRecord m = stored;
        if (m.role == QLatin1String("assistant") && !targetProvider.isEmpty() &&
            m.provider != targetProvider) {
            QJsonArray portable;
            for (const auto &b : m.content) {
                const QJsonObject o = b.toObject();
                if (o.value("type").toString() == QLatin1String("text") &&
                    !o.value("text").toString().isEmpty())
                    portable.append(QJsonObject{{"type", "text"}, {"text", o.value("text")}});
            }
            if (portable.isEmpty())
                continue;
            m.content = portable;
        }
        if (!out.isEmpty()) {
            QJsonObject last = out.last().toObject();
            if (last.value("role").toString() == m.role && m.role == QLatin1String("user")) {
                QJsonArray merged = last.value("content").toArray();
                for (const auto &b : m.content)
                    merged.append(b);
                last.insert("content", merged);
                out[out.size() - 1] = last;
                continue;
            }
        }
        out.append(QJsonObject{{"role", m.role}, {"content", m.content}});
    }
    return out;
}

QList<TranscriptModel::Item> SessionManager::itemsFromMessages(const QList<MessageRecord> &messages)
{
    QList<TranscriptModel::Item> items;
    for (const MessageRecord &m : messages) {
        if (m.role == QLatin1String("user")) {
            QStringList parts;
            for (const auto &b : m.content)
                if (b.toObject().value("type").toString() == QLatin1String("text"))
                    parts << b.toObject().value("text").toString();
            if (!parts.isEmpty())
                items.append({QStringLiteral("user"), parts.join(QStringLiteral("\n\n"))});
            continue;
        }
        for (const auto &v : m.content) {
            const QJsonObject b = v.toObject();
            const QString type = b.value("type").toString();
            if (type == QLatin1String("text")) {
                items.append({QStringLiteral("assistant"), b.value("text").toString()});
            } else if (type == QLatin1String("thinking")) {
                items.append({QStringLiteral("thinking"), b.value("thinking").toString()});
            } else if (type == QLatin1String("tool_use")) {
                TranscriptModel::Item t{QStringLiteral("tool")};
                t.title = b.value("name").toString();
                t.icon = QStringLiteral("terminal");
                items.append(t);
            }
        }
        if (m.stopReason == QLatin1String("max_tokens"))
            items.append({QStringLiteral("notice"), tr("The response reached the output limit.")});
    }
    return items;
}

// --- Projects ----------------------------------------------------------------

std::optional<ProjectRecord> SessionManager::project(const QString &id) const
{
    for (const ProjectRecord &p : m_store.projects())
        if (p.id == id)
            return p;
    return std::nullopt;
}

void SessionManager::rebuildProjects()
{
    const QDateTime now = QDateTime::currentDateTime();
    QVariantList out;
    for (const ProjectRecord &p : m_store.projects()) {
        if (!m_branches.contains(p.id))
            m_branches.insert(p.id, readBranch(p.path));
        QVariantList sessions;
        for (const SessionRecord &s : m_store.sessions(p.id)) {
            sessions.append(QVariantMap{{"id", s.id},
                                        {"title", s.title},
                                        {"agent", s.model},
                                        {"time", relativeTime(s.updatedAt, now)},
                                        {"running", m_runs.contains(s.id)}});
        }
        out.append(QVariantMap{{"id", p.id},
                               {"name", p.name},
                               {"path", QDir::toNativeSeparators(p.path)},
                               {"branch", m_branches.value(p.id)},
                               {"expanded", p.expanded},
                               {"sessions", sessions}});
    }
    m_projects = out;
    emit projectsChanged();
}

QString SessionManager::addProject(const QString &pathOrUrl)
{
    const QUrl url(pathOrUrl);
    QString path = url.isLocalFile() ? url.toLocalFile() : pathOrUrl;
    if (path.trimmed().isEmpty())
        return {};
    path = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    if (const auto existing = m_store.projectByPath(path)) {
        newSession(existing->id);
        return existing->id;
    }
    ProjectRecord p;
    p.id = newId();
    p.path = path;
    p.name = QFileInfo(path).fileName();
    if (p.name.isEmpty())
        p.name = QDir::toNativeSeparators(path);
    p.createdAt = QDateTime::currentDateTime();
    if (!m_store.addProject(p))
        return {};
    m_branches.remove(p.id);
    rebuildProjects();
    newSession(p.id);
    return p.id;
}

void SessionManager::removeProject(const QString &id)
{
    for (const SessionRecord &s : m_store.sessions(id))
        deleteSession(s.id);
    m_store.removeProject(id);
    m_branches.remove(id);
    if (m_currentProject == id) {
        const QList<ProjectRecord> rest = m_store.projects();
        setCurrent(rest.isEmpty() ? QString() : rest.first().id, {});
    }
    rebuildProjects();
}

void SessionManager::setExpanded(const QString &id, bool expanded)
{
    m_store.setExpanded(id, expanded);
    rebuildProjects();
}

// --- Sessions ----------------------------------------------------------------

void SessionManager::setCurrent(const QString &projectId, const QString &sessionId)
{
    if (projectId == m_currentProject && sessionId == m_currentSession)
        return;
    m_currentProject = projectId;
    m_currentSession = sessionId;
    m_store.setSetting(QStringLiteral("ui.project"), projectId);
    emit currentChanged();
    emit runningChanged();
}

void SessionManager::newSession(const QString &projectId)
{
    if (!project(projectId))
        return;
    m_store.setExpanded(projectId, true);
    setCurrent(projectId, {});
    rebuildProjects();
}

void SessionManager::openSession(const QString &id)
{
    const auto s = m_store.session(id);
    if (!s)
        return;
    if (!s->model.isEmpty())
        m_model = s->model;
    if (!s->effort.isEmpty())
        m_effort = s->effort;
    if (!s->permission.isEmpty())
        m_permission = s->permission;
    emit runSettingsChanged();
    setCurrent(s->projectId, id);
}

void SessionManager::deleteSession(const QString &id)
{
    if (m_runs.contains(id) && m_runs[id].stream)
        m_runs[id].stream->cancel();
    m_runs.remove(id);
    m_queues.remove(id);
    m_store.removeSession(id);
    if (TranscriptModel *t = m_transcripts.take(id))
        t->deleteLater();
    if (m_currentSession == id)
        setCurrent(m_currentProject, {});
    rebuildProjects();
}

QAbstractItemModel *SessionManager::transcript()
{
    if (m_currentSession.isEmpty())
        return &m_draft;
    return transcriptFor(m_currentSession);
}

TranscriptModel *SessionManager::transcriptFor(const QString &sessionId)
{
    if (TranscriptModel *t = m_transcripts.value(sessionId))
        return t;
    auto *t = new TranscriptModel(this); // parented: QML must not take ownership
    t->reset(itemsFromMessages(m_store.messages(sessionId)));
    m_transcripts.insert(sessionId, t);
    return t;
}

bool SessionManager::running() const
{
    return !m_currentSession.isEmpty() && m_runs.contains(m_currentSession);
}

bool SessionManager::canRetry() const
{
    if (m_currentSession.isEmpty() || m_runs.contains(m_currentSession))
        return false;
    const QList<MessageRecord> history = m_store.messages(m_currentSession);
    return !history.isEmpty() && history.last().role == QLatin1String("user");
}

QString SessionManager::status() const
{
    return running() ? m_runs.value(m_currentSession).status : QString();
}

// --- Run settings ------------------------------------------------------------

void SessionManager::persistRunSettings()
{
    m_store.setSetting(QStringLiteral("run.model"), m_model);
    m_store.setSetting(QStringLiteral("run.effort"), m_effort);
    m_store.setSetting(QStringLiteral("run.permission"), m_permission);
    if (m_currentSession.isEmpty())
        return;
    if (auto s = m_store.session(m_currentSession)) {
        s->model = m_model;
        s->effort = m_effort;
        s->permission = m_permission;
        if (IProvider *p = m_registry ? m_registry->providerForModel(m_model) : nullptr)
            s->provider = p->id();
        m_store.updateSession(*s);
        rebuildProjects();
    }
}

void SessionManager::setModel(const QString &model)
{
    if (model == m_model)
        return;
    m_model = model;
    persistRunSettings();
    emit runSettingsChanged();
}

void SessionManager::setEffort(const QString &effort)
{
    if (effort == m_effort)
        return;
    m_effort = effort;
    persistRunSettings();
    emit runSettingsChanged();
}

void SessionManager::setPermission(const QString &permission)
{
    if (permission == m_permission)
        return;
    m_permission = permission;
    persistRunSettings();
    emit runSettingsChanged();
}

void SessionManager::ensureModel()
{
    if (!m_model.isEmpty() || !m_registry)
        return;
    const QList<ModelInfo> models = m_registry->allModels();
    if (!models.isEmpty())
        setModel(models.first().id);
}

// --- Agent loop --------------------------------------------------------------

QString SessionManager::systemPrompt(const ProjectRecord &p) const
{
    return QStringLiteral(
               "You are Skyrix, a coding agent running inside the Skyrix Code desktop app.\n"
               "Project: %1\nWorking directory: %2\nToday's date: %3\n\n"
               "This version has no tools yet: you cannot read or edit files, run commands or "
               "browse the web. Say so plainly instead of pretending, and when you need to see "
               "code, "
               "ask the user to paste it. Answer in GitHub-flavored Markdown; put code in fenced "
               "blocks with a language tag.")
        .arg(p.name, QDir::toNativeSeparators(p.path), QDate::currentDate().toString(Qt::ISODate));
}

bool SessionManager::send(const QString &rawText)
{
    const QString text = rawText.trimmed();
    if (text.isEmpty() || m_currentProject.isEmpty())
        return false;
    if (running()) {
        m_queues[m_currentSession].append({newId(), text});
        emit queueChanged();
        return true;
    }

    if (m_currentSession.isEmpty()) {
        const QDateTime now = QDateTime::currentDateTime();
        SessionRecord s;
        s.id = newId();
        s.projectId = m_currentProject;
        s.title = titleFrom(text);
        s.model = m_model;
        if (IProvider *p = m_registry ? m_registry->providerForModel(m_model) : nullptr)
            s.provider = p->id();
        s.effort = m_effort;
        s.permission = m_permission;
        s.createdAt = now;
        s.updatedAt = now;
        if (!m_store.addSession(s))
            return false;
        transcriptFor(s.id);
        setCurrent(m_currentProject, s.id);
    }

    return deliver(m_currentSession, text);
}

bool SessionManager::deliver(const QString &sessionId, const QString &text)
{
    MessageRecord m;
    m.sessionId = sessionId;
    m.role = QStringLiteral("user");
    m.content = textContent(text);
    if (!m_store.appendMessage(m))
        return false;
    transcriptFor(sessionId)->append({QStringLiteral("user"), text});
    touch(sessionId);
    startTurn(sessionId);
    return true;
}

QVariantList SessionManager::queue() const
{
    QVariantList out;
    for (const Queued &q : m_queues.value(m_currentSession))
        out.append(QVariantMap{{"id", q.id}, {"text", q.text}});
    return out;
}

void SessionManager::interrupt(const QString &sessionId)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return;
    it->sawError = true; // reported by the notice below
    if (QPointer<ProviderStream> s = it->stream)
        s->cancel(); // finished(false) is emitted synchronously
    else
        onFinished(sessionId, false, {}, {}); // demo run without a stream
}

bool SessionManager::sendNow(const QString &rawText)
{
    QString text = rawText.trimmed();
    if (m_currentSession.isEmpty())
        return send(text);
    QList<Queued> &q = m_queues[m_currentSession];
    if (text.isEmpty()) {
        if (q.isEmpty())
            return false;
        text = q.takeFirst().text;
        emit queueChanged();
    }
    if (running()) {
        interrupt(m_currentSession);
        addNotice(m_currentSession, tr("Interrupted to send your next message."));
    }
    return deliver(m_currentSession, text);
}

void SessionManager::sendQueuedNow(const QString &id)
{
    const QString text = takeQueued(id);
    if (!text.isEmpty())
        sendNow(text);
}

void SessionManager::removeQueued(const QString &id) { takeQueued(id); }

QString SessionManager::takeQueued(const QString &id)
{
    QList<Queued> &q = m_queues[m_currentSession];
    for (qsizetype i = 0; i < q.size(); ++i) {
        if (q[i].id == id) {
            const QString text = q.takeAt(i).text;
            emit queueChanged();
            return text;
        }
    }
    return {};
}

void SessionManager::drainQueue(const QString &sessionId)
{
    if (m_runs.contains(sessionId) || !m_store.session(sessionId))
        return;
    QList<Queued> &q = m_queues[sessionId];
    if (q.isEmpty())
        return;
    const QString text = q.takeFirst().text;
    if (sessionId == m_currentSession)
        emit queueChanged();
    deliver(sessionId, text);
}

void SessionManager::retry()
{
    const QString id = m_currentSession;
    if (id.isEmpty() || m_runs.contains(id))
        return;
    const QList<MessageRecord> history = m_store.messages(id);
    if (history.isEmpty() || history.last().role != QLatin1String("user"))
        return;
    startTurn(id);
}

void SessionManager::stop()
{
    if (!running())
        return;
    const QString id = m_currentSession;
    interrupt(id);
    addNotice(id, m_queues.value(id).isEmpty() ? tr("Stopped.")
                                               : tr("Stopped. Queued messages are paused."));
}

void SessionManager::touch(const QString &sessionId)
{
    if (auto s = m_store.session(sessionId)) {
        s->updatedAt = QDateTime::currentDateTime();
        m_store.updateSession(*s);
    }
    rebuildProjects();
}

void SessionManager::addError(const QString &sessionId, const QString &title, const QString &text)
{
    TranscriptModel::Item e{QStringLiteral("error"), text};
    e.title = title;
    transcriptFor(sessionId)->append(e);
    if (sessionId == m_currentSession)
        emit runningChanged(); // canRetry may have changed
}

void SessionManager::addNotice(const QString &sessionId, const QString &text)
{
    transcriptFor(sessionId)->append({QStringLiteral("notice"), text});
}

void SessionManager::startTurn(const QString &sessionId)
{
    const auto session = m_store.session(sessionId);
    const auto proj = session ? project(session->projectId) : std::nullopt;
    if (!session || !proj)
        return;

    const QString model = session->model.isEmpty() ? m_model : session->model;
    // The session's provider wins when several providers list the same model id.
    IProvider *provider = nullptr;
    if (m_registry && !session->provider.isEmpty())
        if (IProvider *p = m_registry->provider(session->provider))
            for (const ModelInfo &mi : p->models())
                if (mi.id == model)
                    provider = p;
    if (!provider && m_registry && !model.isEmpty())
        provider = m_registry->providerForModel(model);
    if (model.isEmpty()) {
        addError(sessionId, tr("No model selected"),
                 tr("Connect a provider in Settings → Providers, then pick a model below."));
        return;
    }
    if (!provider || !provider->isConfigured()) {
        addError(sessionId, tr("Model unavailable"),
                 tr("No connected provider offers `%1`. Connect one in Settings → Providers, "
                    "or pick another model.")
                     .arg(model));
        return;
    }

    ChatRequest req;
    req.model = model;
    req.system = systemPrompt(*proj);
    req.messages = buildHistory(m_store.messages(sessionId), provider->id());
    req.effort = session->effort.isEmpty() ? m_effort : session->effort;
    for (const ModelInfo &mi : provider->models())
        if (mi.id == model && mi.maxOutputTokens > 0)
            req.maxTokens = std::min<qint64>(req.maxTokens, mi.maxOutputTokens);

    Run run;
    run.model = model;
    run.provider = provider->id();
    run.status = tr("Waiting for the model");
    ProviderStream *stream = provider->stream(req, this);
    run.stream = stream;
    m_runs.insert(sessionId, run);
    connect(stream, &ProviderStream::event, this,
            [this, sessionId](const AgentEvent &e) { onEvent(sessionId, e); });
    connect(
        stream, &ProviderStream::finished, this,
        [this, sessionId, stream](bool ok, const QJsonArray &content, const QString &stopReason) {
            onFinished(sessionId, ok, content, stopReason);
            stream->deleteLater();
        });
    rebuildProjects();
    if (sessionId == m_currentSession)
        emit runningChanged();
}

void SessionManager::onEvent(const QString &sessionId, const AgentEvent &e)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return;
    Run &run = *it;
    TranscriptModel *t = transcriptFor(sessionId);
    const QString before = run.status;
    using T = AgentEvent::Type;
    switch (e.type) {
    case T::BlockStart:
        if (e.blockKind == QLatin1String("text")) {
            TranscriptModel::Item a{QStringLiteral("assistant")};
            a.streaming = true;
            run.rows.insert(e.blockIndex, t->append(a));
            run.status = tr("Writing");
        } else if (e.blockKind == QLatin1String("thinking")) {
            TranscriptModel::Item th{QStringLiteral("thinking")};
            th.streaming = true;
            run.rows.insert(e.blockIndex, t->append(th));
            run.status = tr("Thinking");
        } else if (e.blockKind == QLatin1String("tool_use")) {
            run.status = tr("Preparing a tool call");
        }
        break;
    case T::TextDelta:
    case T::ThinkingDelta:
        t->appendText(run.rows.value(e.blockIndex, -1), e.text);
        break;
    case T::BlockStop:
        t->setStreaming(run.rows.value(e.blockIndex, -1), false);
        break;
    case T::UsageUpdate:
    case T::MessageStop:
        run.usage = e.usage;
        break;
    case T::Error:
        run.sawError = true;
        addError(sessionId, friendlyTitle(e.errorType), friendlyError(e.errorType, e.text));
        break;
    default:
        break;
    }
    if (run.status != before && sessionId == m_currentSession)
        emit runningChanged();
}

void SessionManager::onFinished(const QString &sessionId, bool ok, const QJsonArray &content,
                                const QString &stopReason)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return;
    const Run run = std::move(*it);
    m_runs.erase(it);

    TranscriptModel *t = transcriptFor(sessionId);
    for (int row : run.rows)
        t->setStreaming(row, false);
    t->flush();

    // Tokens are billed even for stopped turns: record once per call.
    const Usage &u = run.usage;
    if (m_stats && (u.inputTokens || u.outputTokens || u.cacheReadTokens || u.cacheWriteTokens)) {
        UsageRecord r;
        r.at = QDateTime::currentDateTime();
        r.provider = run.provider;
        r.model = run.model;
        if (const auto s = m_store.session(sessionId))
            if (const auto p = project(s->projectId))
                r.project = p->path;
        r.session = sessionId;
        r.usage = u;
        // Spend only where the provider API reports prices (e.g. OpenRouter).
        if (IProvider *p = m_registry ? m_registry->provider(run.provider) : nullptr)
            for (const ModelInfo &mi : p->models())
                if (mi.id == run.model && mi.pricingKnown)
                    r.costUsd =
                        (u.inputTokens * mi.pricing.input + u.outputTokens * mi.pricing.output +
                         u.cacheReadTokens * mi.pricing.cacheRead +
                         u.cacheWriteTokens * mi.pricing.cacheWrite) /
                        1e6;
        m_stats->record(r);
    }

    if (ok && stopReason == QLatin1String("tool_use")) {
        // No tools are offered yet; a tool_use turn without a tool_result would make
        // the history invalid, so it is shown but not stored.
        addError(sessionId, tr("Tool call not available"),
                 tr("The model asked to use a tool. Tools arrive in a later version of Skyrix."));
    } else if (ok) {
        MessageRecord m;
        m.sessionId = sessionId;
        m.role = QStringLiteral("assistant");
        m.provider = run.provider;
        m.content = content;
        m.stopReason = stopReason;
        m_store.appendMessage(m);
        if (stopReason == QLatin1String("max_tokens"))
            addNotice(sessionId, tr("The response reached the output limit."));
        else if (stopReason == QLatin1String("refusal"))
            addError(sessionId, tr("Declined"), tr("The model declined to answer this request."));
    } else if (!run.sawError) {
        addError(sessionId, tr("Request failed"), tr("The response ended unexpectedly."));
    }

    touch(sessionId);
    if (sessionId == m_currentSession)
        emit runningChanged();

    // A completed turn hands over to the next queued message; a stopped or failed
    // one pauses the queue until the user acts.
    if (ok && stopReason != QLatin1String("tool_use") && !m_queues.value(sessionId).isEmpty())
        QTimer::singleShot(0, this, [this, sessionId] { drainQueue(sessionId); });
}

// --- Demo data ---------------------------------------------------------------

void SessionManager::seedDemo()
{
    const QDateTime now = QDateTime::currentDateTime();
    struct DemoSession {
        const char *id, *title, *model;
        int minutesAgo;
    };
    struct DemoProject {
        const char *id, *name, *path;
        bool expanded;
        QList<DemoSession> sessions;
    };
    const QList<DemoProject> demo = {
        {"skyrix",
         "Skyrix Code",
         "~/Desktop/Skyrix/Projects/Skyrix Code",
         true,
         {{"s-tokens", "Design system tokens", "claude-opus-5-5", 2},
          {"s-provider", "Provider registry", "claude-sonnet-5-5", 130},
          {"s-pty", "Terminal spike with ConPTY", "claude-opus-5-5", 60 * 24 * 2}}},
        {"web",
         "Skyrix Website",
         "~/Projects/skyrix-web",
         true,
         {{"s-hero", "Landing page hero", "claude-opus-5-5", 60 * 26},
          {"s-blog", "Blog MDX pipeline", "claude-haiku-5-5", 60 * 24 * 3}}},
        {"billing",
         "Billing API",
         "~/work/billing-api",
         false,
         {{"s-stripe", "Stripe webhook retries", "claude-sonnet-5-5", 60 * 24 * 9}}},
    };
    int order = 0;
    for (const DemoProject &dp : demo) {
        ProjectRecord p{QString::fromLatin1(dp.id), QString::fromLatin1(dp.name),
                        QString::fromLatin1(dp.path), now.addSecs(-86400 * 30 + order++),
                        dp.expanded};
        m_store.addProject(p);
        for (const DemoSession &ds : dp.sessions) {
            const QDateTime at = now.addSecs(qint64(-60) * ds.minutesAgo);
            m_store.addSession({QString::fromLatin1(ds.id), p.id, QString::fromLatin1(ds.title),
                                QString::fromLatin1(ds.model), QStringLiteral("anthropic"),
                                QStringLiteral("high"), QStringLiteral("ask"), at, at});
        }
    }

    auto add = [this](const QString &session, const QString &role, const QJsonArray &content,
                      const QString &stop = {}) {
        MessageRecord m;
        m.sessionId = session;
        m.role = role;
        m.provider = QStringLiteral("anthropic");
        m.content = content;
        m.stopReason = stop;
        m_store.appendMessage(m);
    };
    const QString s = QStringLiteral("s-tokens");
    add(s, "user",
        textContent(
            QStringLiteral("Rework the colour tokens: neutral graphite backgrounds, keep the "
                           "logo gradient only for agent activity.")));
    add(s, "assistant",
        QJsonArray{
            QJsonObject{
                {"type", "thinking"},
                {"thinking",
                 QStringLiteral("The user wants achromatic backgrounds. I should keep the "
                                "gradient as a dedicated signal token and check WCAG contrast "
                                "for muted text in all three themes.")},
                {"signature", "demo"}},
            QJsonObject{
                {"type", "text"},
                {"text",
                 QStringLiteral("## Graphite palette\n\n"
                                "Backgrounds become achromatic and the brand gradient moves into "
                                "`signalStart` / `signalEnd`. Muted text at `#7A7A7A` keeps "
                                "*4.6:1* contrast on the canvas.\n\n"
                                "| Token | Dark | Contrast |\n|:------|:-----|-------:|\n"
                                "| `textPrimary` | #EDEDED | 15.8:1 |\n"
                                "| `textSecondary` | #A1A1A1 | 7.9:1 |\n"
                                "| `textMuted` | #7A7A7A | 4.6:1 |\n\n"
                                "```python\ndef contrast(a: str, b: str) -> float:\n"
                                "    la, lb = luminance(a), luminance(b)\n"
                                "    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)\n```\n")}}},
        QStringLiteral("end_turn"));
    add(s, "user", textContent(QStringLiteral("Now check the light theme too.")));
    m_transcripts.clear();
    addError(s, friendlyTitle(QStringLiteral("overloaded_error")),
             friendlyError(QStringLiteral("overloaded_error"), {}));
    // A turn frozen mid-stream, so screenshots show the live state.
    const QString live = QStringLiteral("s-provider");
    add(live, "user",
        textContent(
            QStringLiteral("Add a provider registry that resolves a model id to its provider.")));
    TranscriptModel *t = transcriptFor(live);
    TranscriptModel::Item th{QStringLiteral("thinking"),
                             QStringLiteral("Registry owns providers; lookup by exact model id.")};
    t->append(th);
    TranscriptModel::Item a{
        QStringLiteral("assistant"),
        QStringLiteral("I'll add `ProviderRegistry` with `providerForModel()`, which returns the "
                       "first provider that lists the model:\n\n"
                       "```cpp\nIProvider *providerForModel(const QString &id) const;\n```\n\n"
                       "Then the agent loop asks it for")};
    a.streaming = true;
    t->append(a);
    Run run;
    run.model = QStringLiteral("claude-sonnet-5-5");
    run.provider = QStringLiteral("anthropic");
    run.status = tr("Writing");
    run.sawError = true; // no "ended unexpectedly" error when stopped
    m_runs.insert(live, run);
    m_queues[live] = {{newId(), QStringLiteral("Also add a unit test for an unknown model id.")},
                      {newId(), QStringLiteral("Then update the handoff doc.")}};
    m_currentProject = QStringLiteral("skyrix");
    rebuildProjects();
    emit currentChanged();
}

} // namespace skyrix
