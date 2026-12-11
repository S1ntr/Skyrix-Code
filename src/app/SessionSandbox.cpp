// Sandbox sessions: the agent works in a git worktree of the project (its own folder and
// branch); the user applies its changes to the project folder or discards them.
#include "app/SessionManager.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUuid>

namespace skyrix {

void SessionManager::setSandbox(bool on)
{
    if (on == m_sandbox)
        return;
    m_sandbox = on;
    m_store.setSetting(QStringLiteral("run.sandbox"), on ? QStringLiteral("1") : QString());
    emit runSettingsChanged();
}

bool SessionManager::sandboxAvailable() const
{
    const auto p = project(m_currentProject);
    return p && QFileInfo::exists(p->path + QStringLiteral("/.git"));
}

QString SessionManager::currentRoot() const
{
    return QDir::toNativeSeparators(currentProjectPath());
}

QString SessionManager::worktreesDir() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
           QStringLiteral("/worktrees");
}

QVariantMap SessionManager::sandboxInfo() const
{
    const auto s = m_currentSession.isEmpty() ? std::nullopt : m_store.session(m_currentSession);
    const bool preparing = s && !s->sandboxed() && m_sandboxBusy.contains(s->id);
    if (!s || (!s->sandboxed() && !preparing))
        return {{"active", false}};
    return {{"active", s->sandboxed()},
            {"preparing", preparing},
            {"busy", m_sandboxBusy.contains(s->id)},
            {"branch", s->sandboxBranch},
            {"worktree", QDir::toNativeSeparators(s->worktree)},
            {"changes", m_sandboxChanges.value(s->id, -1)}};
}

void SessionManager::startSandboxed(const QString &sessionId, const QString &text,
                                    const QVariantList &attachments)
{
    const auto s = m_store.session(sessionId);
    const auto p = s ? project(s->projectId) : std::nullopt;
    if (!p)
        return;
    m_sandboxBusy.insert(sessionId);
    emit sandboxChanged();
    const QString root = QDir::cleanPath(p->path);
    m_sandboxSvc->create(
        root, worktreesDir(), s->title,
        [this, sessionId, root, text, attachments](const SandboxInfo &info, const QString &error) {
            m_sandboxBusy.remove(sessionId);
            auto rec = m_store.session(sessionId);
            if (!rec) { // deleted meanwhile: its worktree goes too
                if (!info.worktree.isEmpty())
                    m_sandboxSvc->discard(root, info, [](const QString &) {});
                return;
            }
            if (!error.isEmpty()) {
                // Never quietly in the project folder instead: the message waits.
                m_queues[sessionId].prepend(
                    {QUuid::createUuid().toString(QUuid::WithoutBraces), text, attachments});
                saveQueues();
                if (sessionId == m_currentSession)
                    emit queueChanged();
                addError(sessionId, tr("Sandbox not created"),
                         error + QStringLiteral("\n\n") +
                             tr("Your message waits in the queue. Fix the problem, or start a "
                                "session without the sandbox."));
                emit sandboxChanged();
                return;
            }
            rec->worktree = info.worktree;
            rec->sandboxBase = info.base;
            rec->sandboxBranch = info.branch;
            m_store.updateSession(*rec);
            m_sandboxChanges.insert(sessionId, 0);
            emit sandboxChanged();
            rebuildProjects();
            deliver(sessionId, text, attachments);
            // Messages written while it was being made follow.
            if (!m_runs.contains(sessionId) && !m_queues.value(sessionId).isEmpty())
                drainQueue(sessionId);
        });
}

void SessionManager::refreshSandbox()
{
    const auto s = m_store.session(m_currentSession);
    if (!s || !s->sandboxed())
        return;
    const QString id = s->id;
    m_sandboxSvc->changes(s->worktree, s->sandboxBase, [this, id](const QStringList &files) {
        m_sandboxChanges.insert(id, int(files.size()));
        if (id == m_currentSession)
            emit sandboxChanged();
    });
}

void SessionManager::applySandbox()
{
    const auto s = m_store.session(m_currentSession);
    const auto p = s ? project(s->projectId) : std::nullopt;
    if (!p || !s->sandboxed() || m_sandboxBusy.contains(s->id) || m_runs.contains(s->id))
        return;
    const QString id = s->id;
    m_sandboxBusy.insert(id);
    emit sandboxChanged();
    m_sandboxSvc->apply(
        QDir::cleanPath(p->path), {s->worktree, s->sandboxBase, s->sandboxBranch},
        [this, id](const QStringList &files, const QString &newBase, const QString &error) {
            m_sandboxBusy.remove(id);
            if (auto rec = m_store.session(id); rec && newBase != rec->sandboxBase) {
                rec->sandboxBase = newBase;
                m_store.updateSession(*rec);
                m_sandboxChanges.insert(id, 0);
            }
            if (!error.isEmpty())
                addError(id, tr("Changes not applied"), error);
            else if (files.isEmpty())
                addNotice(id, tr("Nothing to apply: the sandbox has no changes."));
            else
                addNotice(id, tr("Applied %n changed file(s) to the project folder.", nullptr,
                                 int(files.size())));
            emit sandboxChanged();
        });
}

void SessionManager::discardSandbox()
{
    const auto s = m_store.session(m_currentSession);
    const auto p = s ? project(s->projectId) : std::nullopt;
    if (!p || !s->sandboxed() || m_sandboxBusy.contains(s->id) || m_runs.contains(s->id))
        return;
    const QString id = s->id;
    m_sandboxBusy.insert(id);
    emit sandboxChanged();
    m_sandboxSvc->discard(QDir::cleanPath(p->path), {s->worktree, s->sandboxBase, s->sandboxBranch},
                          [this, id](const QString &) {
                              m_sandboxBusy.remove(id);
                              m_sandboxChanges.remove(id);
                              if (auto rec = m_store.session(id)) {
                                  rec->worktree.clear();
                                  rec->sandboxBase.clear();
                                  rec->sandboxBranch.clear();
                                  m_store.updateSession(*rec);
                                  addNotice(id, tr("Sandbox discarded. This session now works in "
                                                   "the project folder."));
                              }
                              emit sandboxChanged();
                              rebuildProjects();
                          });
}

} // namespace skyrix
