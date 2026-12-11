// SessionManager: hooks (core/Hooks). Commands the user configured run at points of the
// native agent's work: before and after a tool call, when a prompt is sent, when a session
// starts, when the agent stops and when it waits for the user. A project's own hooks run
// only after the user approved them (they are commands from the repository); the user's
// own settings file is trusted. Official CLI sources run them themselves (the same hooks go to
// the CLI as --settings, see startTurn; it reads the project's .claude files itself).

#include "app/SessionManager.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QTimer>

#include "core/Hooks.h"
#include "core/Skills.h"
#include "platform/ProcessTree.h"
#include "tools/ShellTool.h"

namespace skyrix {

namespace {

// Runs the hooks of one event one after another with the event on stdin.
class HookRun : public QObject {
public:
    HookRun(QList<HookCommand> hooks, QByteArray input, QString root,
            std::function<void(const HookOutcome &)> done, QObject *parent)
        : QObject(parent), m_hooks(std::move(hooks)), m_input(std::move(input)),
          m_root(std::move(root)), m_done(std::move(done))
    {
        m_timer.setSingleShot(true);
        connect(&m_timer, &QTimer::timeout, this, [this] {
            m_timedOut = true;
            if (m_proc)
                m_proc->kill();
        });
        QTimer::singleShot(0, this, [this] { next(); });
    }
    ~HookRun() override
    {
        if (m_proc) {
            m_proc->disconnect(this);
            m_proc->kill();
            m_proc->waitForFinished(1000);
        }
    }

private:
    void next()
    {
        if (m_index >= m_hooks.size()) {
            const HookOutcome o = combineHooks(m_outcomes);
            m_done(o);
            deleteLater();
            return;
        }
        const HookCommand &h = m_hooks[m_index++];
        m_timedOut = false;
        m_proc = new QProcess(this);
        m_proc->setWorkingDirectory(m_root);
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        // The variable Claude Code's hooks use for the project folder, and Skyrix's own.
        env.insert(QStringLiteral("CLAUDE_PROJECT_DIR"), QDir::toNativeSeparators(m_root));
        env.insert(QStringLiteral("SKYRIX_PROJECT_DIR"), QDir::toNativeSeparators(m_root));
        for (auto it = h.env.begin(); it != h.env.end(); ++it)
            env.insert(it.key(), it.value());
        m_proc->setProcessEnvironment(env);
        const QString event = h.event;
        connect(m_proc, &QProcess::finished, this,
                [this, event](int code, QProcess::ExitStatus st) {
                    m_timer.stop();
                    m_outcomes.append(interpretHook(event, st == QProcess::NormalExit ? code : -1,
                                                    m_proc->readAllStandardOutput(),
                                                    m_proc->readAllStandardError(), m_timedOut));
                    m_proc->deleteLater();
                    m_proc = nullptr;
                    next();
                });
        connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart)
                return;
            m_timer.stop();
            HookOutcome o;
            o.error = QStringLiteral("could not start the shell");
            m_outcomes.append(o);
            m_proc->deleteLater();
            m_proc = nullptr;
            next();
        });
        m_timer.start(h.timeoutSec * 1000);
        ShellTool::startShell(*m_proc, m_tree, h.command);
        m_proc->write(m_input);
        m_proc->closeWriteChannel();
    }

    QList<HookCommand> m_hooks;
    QByteArray m_input;
    QString m_root;
    std::function<void(const HookOutcome &)> m_done;
    QList<HookOutcome> m_outcomes;
    QProcess *m_proc = nullptr;
    ProcessTree m_tree;
    QTimer m_timer;
    qsizetype m_index = 0;
    bool m_timedOut = false;
};

} // namespace

QString SessionManager::hooksSettingsFile() const
{
    // Next to the user's skills (~/.skyrix-code/settings.json; dev runs use their own folder).
    const QString skills = m_skills ? m_skills->userDir() : SkillCatalog::defaultUserDir();
    return QFileInfo(skills).dir().filePath(QStringLiteral("settings.json"));
}

QString SessionManager::rootOf(const QString &sessionId) const
{
    const auto s = m_store.session(sessionId);
    if (!s)
        return {};
    // A sandbox works in its worktree; side chats and subagents in their parent's folder.
    if (!s->worktree.isEmpty())
        return QDir::cleanPath(s->worktree);
    if (!s->parentId.isEmpty() && s->parentId != sessionId)
        return rootOf(s->parentId);
    const auto p = project(s->projectId);
    return p ? QDir::cleanPath(p->path) : QString();
}

QList<HookCommand> SessionManager::activeHooks(const QString &root) const
{
    const QList<HookCommand> all = loadHooks(root, hooksSettingsFile());
    const QString trusted = QJsonDocument::fromJson(m_store.setting("hooks.trusted").toUtf8())
                                .object()
                                .value(root)
                                .toString();
    const bool projectOk = !trusted.isEmpty() && trusted == hooksFingerprint(all);
    QList<HookCommand> out;
    for (const HookCommand &h : all)
        if (h.scope != QLatin1String("project") || projectOk)
            out.append(h);
    return out;
}

bool SessionManager::runHooks(const QString &sessionId, const QString &event, const QString &tool,
                              QJsonObject payload, std::function<void(const HookOutcome &)> done)
{
    // Official CLI sources run the hooks themselves (--settings); subagents and side chats keep
    // to the task.
    const auto s = m_store.session(sessionId);
    if (!s || s->isSide())
        return false;
    // A subagent's tool calls are checked like the main agent's; its prompt is not the user's.
    if (s->isAgent() && event != QLatin1String("PreToolUse") &&
        event != QLatin1String("PostToolUse") && event != QLatin1String("Notification"))
        return false;
    if (const auto r = m_runs.constFind(sessionId); r != m_runs.constEnd() && r->cliTools)
        return false;
    const QString root = rootOf(sessionId);
    if (root.isEmpty())
        return false;
    QList<HookCommand> hooks;
    for (const HookCommand &h : activeHooks(root))
        if (hookMatches(h, event, tool))
            hooks.append(h);
    if (hooks.isEmpty())
        return false;
    payload.insert("session_id", sessionId);
    payload.insert("cwd", QDir::toNativeSeparators(root));
    payload.insert("hook_event_name", event);
    if (!tool.isEmpty())
        payload.insert("tool_name", hookToolName(tool));
    QPointer<SessionManager> self(this);
    new HookRun(
        hooks, QJsonDocument(payload).toJson(QJsonDocument::Compact), root,
        [self, sessionId, event, done](const HookOutcome &o) {
            if (!self)
                return;
            if (!o.error.isEmpty())
                self->addNotice(sessionId, tr("%1 hook failed: %2").arg(event, o.error));
            done(o);
        },
        this);
    return true;
}

void SessionManager::notifyHooks(const QString &sessionId, const QString &message)
{
    runHooks(sessionId, QStringLiteral("Notification"), {}, QJsonObject{{"message", message}},
             [](const HookOutcome &) {});
}

QVariantMap SessionManager::hooks() const
{
    if (!m_demoInfo.isEmpty()) // dev (--demo-usage): two project hooks waiting for approval
        return {{"hooks", QVariantList{QVariantMap{{"event", "PreToolUse"},
                                                   {"matcher", "Bash"},
                                                   {"command", "python .skyrix/hooks/block-rm.py"},
                                                   {"scope", "project"}},
                                       QVariantMap{{"event", "PostToolUse"},
                                                   {"matcher", "Edit|Write"},
                                                   {"command", "npx prettier --write \"$FILE\""},
                                                   {"scope", "project"}},
                                       QVariantMap{{"event", "Notification"},
                                                   {"matcher", ""},
                                                   {"command", "notify-send Skyrix"},
                                                   {"scope", "user"}}}},
                {"projectCount", 2},
                {"userCount", 1},
                {"approved", false},
                {"pending", true},
                {"userFile", "~/.skyrix-code/settings.json"}};
    const QString root = currentProjectPath();
    if (root.isEmpty())
        return {};
    const QList<HookCommand> all = loadHooks(root, hooksSettingsFile());
    const QJsonObject trusted =
        QJsonDocument::fromJson(m_store.setting("hooks.trusted").toUtf8()).object();
    const QString fingerprint = hooksFingerprint(all);
    int project = 0, user = 0;
    QVariantList list;
    for (const HookCommand &h : all) {
        (h.scope == QLatin1String("project") ? project : user)++;
        list.append(QVariantMap{{"event", h.event},
                                {"matcher", h.matcher},
                                {"command", h.command},
                                {"scope", h.scope},
                                {"file", QDir::toNativeSeparators(h.file)}});
    }
    const bool approved = project > 0 && trusted.value(root).toString() == fingerprint;
    return {{"hooks", list},
            {"projectCount", project},
            {"userCount", user},
            {"approved", approved},
            {"pending", project > 0 && !approved},
            {"userFile", QDir::toNativeSeparators(hooksSettingsFile())}};
}

void SessionManager::approveHooks()
{
    const QString root = currentProjectPath();
    if (root.isEmpty())
        return;
    QJsonObject trusted =
        QJsonDocument::fromJson(m_store.setting("hooks.trusted").toUtf8()).object();
    trusted.insert(root, hooksFingerprint(loadHooks(root, hooksSettingsFile())));
    m_store.setSetting(QStringLiteral("hooks.trusted"),
                       QString::fromUtf8(QJsonDocument(trusted).toJson(QJsonDocument::Compact)));
    emit hooksChanged();
}

void SessionManager::revokeHooks()
{
    const QString root = currentProjectPath();
    QJsonObject trusted =
        QJsonDocument::fromJson(m_store.setting("hooks.trusted").toUtf8()).object();
    trusted.remove(root);
    m_store.setSetting(QStringLiteral("hooks.trusted"),
                       QString::fromUtf8(QJsonDocument(trusted).toJson(QJsonDocument::Compact)));
    emit hooksChanged();
}

} // namespace skyrix
