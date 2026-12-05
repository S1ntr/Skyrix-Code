#include "core/BrowserBridge.h"

#include <QDebug>

#include <utility>

namespace skyrix {

BrowserBridge::BrowserBridge(QObject *parent) : QObject(parent)
{
    m_linger.setSingleShot(true);
    connect(&m_linger, &QTimer::timeout, this, &BrowserBridge::updateActive);
    m_openWait.setSingleShot(true);
    connect(&m_openWait, &QTimer::timeout, this, [this] {
        const QList<Waiting> waiting = std::exchange(m_waiting, {});
        for (const Waiting &w : waiting)
            w.done({false, {}, QStringLiteral("The browser panel did not open.")});
    });
}

void BrowserBridge::setOpenable(bool openable)
{
    if (openable == m_openable)
        return;
    m_openable = openable;
    emit attachedChanged();
}

void BrowserBridge::setAttached(bool attached)
{
    if (attached == m_attached)
        return;
    m_attached = attached;
    emit attachedChanged();
    if (!attached) // nobody will answer the pending ones
        for (int id : m_pending.keys())
            finish(id, {false, {}, QStringLiteral("The browser panel was closed.")});
    if (attached && !m_waiting.isEmpty()) { // opened for them: now they go
        m_openWait.stop();
        const QList<Waiting> waiting = std::exchange(m_waiting, {});
        for (const Waiting &w : waiting)
            request(w.action, w.args, w.done);
    }
}

void BrowserBridge::request(const QString &action, const QJsonObject &args,
                            std::function<void(const BrowserReply &)> done)
{
    if (!m_attached) {
        if (!m_openable) {
            done({false,
                  {},
                  QStringLiteral("The browser is not available in this build of Skyrix.")});
            return;
        }
        // Closed by the user: open it again for the agent, the request goes once it is up.
        m_waiting.append({action, args, std::move(done)});
        if (!m_openWait.isActive()) {
            m_openWait.start(openTimeoutMs);
            emit openRequested();
        }
        return;
    }
    const int id = m_nextId++;
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, id, action] {
        finish(id,
               {false, {}, QStringLiteral("The browser did not finish “%1” in time.").arg(action)});
    });
    timer->start(timeoutMs);
    m_pending.insert(id, {std::move(done), timer});
    updateActive();
    emit requested(id, action, args.toVariantMap());
}

void BrowserBridge::devRequest(const QString &action, const QVariantMap &args)
{
    request(action, QJsonObject::fromVariantMap(args), [action](const BrowserReply &r) {
        qInfo().noquote() << "bridge" << action << (r.ok ? "ok" : "failed") << ":"
                          << (r.ok ? r.text : r.error);
    });
}

void BrowserBridge::reply(int id, bool ok, const QString &text)
{
    if (ok)
        finish(id, {true, text, {}});
    else
        finish(id, {false, {}, text});
}

void BrowserBridge::finish(int id, const BrowserReply &reply)
{
    const auto it = m_pending.find(id);
    if (it == m_pending.end())
        return; // answered already, or timed out
    Pending p = std::move(*it);
    m_pending.erase(it);
    p.timer->deleteLater();
    m_linger.start(activeLingerMs);
    if (p.done)
        p.done(reply);
}

void BrowserBridge::updateActive()
{
    const bool active = !m_pending.isEmpty() || m_linger.isActive();
    if (active != m_active) {
        m_active = active;
        emit activeChanged();
    }
}

} // namespace skyrix
