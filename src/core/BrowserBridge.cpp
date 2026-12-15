#include "core/BrowserBridge.h"
#include "core/Attachments.h"
#include <QDir>
#include <QImage>
#include <QPointer>
#include <QThreadPool>

#include <QDebug>

#include <utility>

namespace skyrix {

BrowserBridge::BrowserBridge(QObject *parent) : QObject(parent)
{
    m_clock.start();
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
            request(w.session, w.action, w.args, w.done);
    }
}

void BrowserBridge::adoptDraft(const QString &id)
{
    if (id.isEmpty())
        return;
    for (Pending &p : m_pending)
        if (p.session.isEmpty())
            p.session = id;
    for (Waiting &w : m_waiting)
        if (w.session.isEmpty())
            w.session = id;
    if (m_lingerUntil.contains(QString()))
        m_lingerUntil.insert(id, m_lingerUntil.take(QString()));
    m_store.rename(QString(), id);
    emit sessionRenamed(QString(), id);
    updateActive();
}

void BrowserBridge::closeSession(const QString &id)
{
    for (int pid : m_pending.keys())
        if (m_pending.value(pid).session == id)
            finish(pid, {false, {}, QStringLiteral("The session was closed.")});
    for (qsizetype i = m_waiting.size() - 1; i >= 0; --i)
        if (m_waiting.at(i).session == id)
            m_waiting.takeAt(i).done({false, {}, QStringLiteral("The session was closed.")});
    m_lingerUntil.remove(id);
    emit sessionClosed(id);
    m_store.remove(id); // after the panel closed it: nothing saves it again
    updateActive();
}

void BrowserBridge::request(const QString &requester, const QString &action,
                            const QJsonObject &args, std::function<void(const BrowserReply &)> done)
{
    // A subagent or a side chat: the browser of the session it belongs to.
    const QString session = m_resolve ? m_resolve(requester) : requester;
    if (!m_attached) {
        if (!m_openable) {
            done({false,
                  {},
                  QStringLiteral("The browser is not available in this build of Skyrix.")});
            return;
        }
        // Closed by the user: open it again for the agent, the request goes once it is up.
        m_waiting.append({session, action, args, std::move(done)});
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
    // Waiting, a script's Promise and an action's effects on the page take their own time.
    int extra = 0;
    if (action == QLatin1String("wait"))
        extra = args.value(QStringLiteral("seconds")).toInt() * 1000;
    else if (action == QLatin1String("eval"))
        extra = 30000;
    else if (QStringList{"click", "type", "press", "select", "hover", "navigate"}.contains(action))
        extra = 10000;
    timer->start(timeoutMs + extra);
    m_pending.insert(id, {session, std::move(done), timer});
    updateActive();
    emit requested(id, session, action, args.toVariantMap());
}

void BrowserBridge::devRequest(const QString &session, const QString &action,
                               const QVariantMap &args)
{
    request(session, action, QJsonObject::fromVariantMap(args),
            [session, action](const BrowserReply &r) {
                qInfo().noquote() << "bridge"
                                  << (session.isEmpty() ? QStringLiteral("(draft)") : session)
                                  << action << (r.ok ? "ok" : "failed") << ":"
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

void BrowserBridge::replyImage(int id, const QVariant &image, const QString &text)
{
    const QImage img = image.value<QImage>();
    if (img.isNull() || m_imageDir.isEmpty()) {
        finish(id, {false, {}, QStringLiteral("The page could not be captured.")});
        return;
    }
    QPointer<BrowserBridge> self(this);
    const QString dir = m_imageDir;
    QThreadPool::globalInstance()->start([self, id, img, dir, text] {
        const Attachment a = prepareImage(img, QStringLiteral("page.png"), dir);
        QMetaObject::invokeMethod(
            self.data(),
            [self, id, a, text] {
                if (!self)
                    return;
                if (!a.error.isEmpty()) {
                    self->finish(id, {false, {}, a.error});
                    return;
                }
                BrowserReply r{true,
                               text + QStringLiteral("\n(If you cannot see the picture, read it "
                                                     "from: %1)")
                                          .arg(QDir::toNativeSeparators(a.path)),
                               {},
                               QJsonArray{toolImageBlock(a)}};
                self->finish(id, r);
            },
            Qt::QueuedConnection);
    });
}

void BrowserBridge::finish(int id, const BrowserReply &reply)
{
    const auto it = m_pending.find(id);
    if (it == m_pending.end())
        return; // answered already, or timed out
    Pending p = std::move(*it);
    m_pending.erase(it);
    p.timer->deleteLater();
    m_lingerUntil.insert(p.session, m_clock.elapsed() + activeLingerMs);
    updateActive();
    if (p.done)
        p.done(reply);
}

void BrowserBridge::updateActive()
{
    // Busy: a request waits for an answer, or one ended a moment ago.
    const qint64 now = m_clock.elapsed();
    QStringList active;
    qint64 next = -1;
    for (auto it = m_lingerUntil.begin(); it != m_lingerUntil.end();) {
        if (it.value() <= now) {
            it = m_lingerUntil.erase(it);
            continue;
        }
        active << it.key();
        next = next < 0 ? it.value() : qMin(next, it.value());
        ++it;
    }
    for (const Pending &p : std::as_const(m_pending))
        if (!active.contains(p.session))
            active << p.session;
    active.sort();
    if (next >= 0)
        m_linger.start(int(next - now) + 1);
    else
        m_linger.stop();
    if (active != m_activeSessions) {
        m_activeSessions = active;
        emit activeChanged();
    }
}

} // namespace skyrix
