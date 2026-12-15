#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <functional>

#include "core/BrowserStore.h"

namespace skyrix {

struct BrowserReply {
    bool ok = false;
    QString text;      // what the tool hands the model (page text, result of a script, …)
    QString error;     // why it failed, for the model
    QJsonArray images; // pictures for the model (a screenshot), image blocks by reference
};

// The side panel's browser as the agent sees it. Actions: open {url}, snapshot {},
// click {ref}, type {ref, text, submit}, eval {script}. Every session has a browser of its
// own: `session` is the session whose agent asks.
class IBrowser {
public:
    virtual ~IBrowser() = default;
    // A browser panel is there to do the work (the build has WebEngine and the panel
    // exists). Without one the browser tools answer with an error.
    virtual bool available() const = 0;
    // Asynchronous; `done` runs once, on the caller's thread.
    virtual void request(const QString &session, const QString &action, const QJsonObject &args,
                         std::function<void(const BrowserReply &)> done) = 0;
};

// IBrowser for the QML browser panel. The panel attaches itself, receives each request
// as `requested(id, session, action, args)`, does it in that session's own browser (its
// tabs and its own clean profile; sessions never see each other's pages, and several work
// at once) and answers with reply(id, …). A request the panel does not answer in time
// fails. A session is active while its agent uses the browser and a moment after, for the
// signal line and the top bar's indicator.
class BrowserBridge : public QObject, public IBrowser {
    Q_OBJECT
    Q_PROPERTY(bool attached READ attached WRITE setAttached NOTIFY attachedChanged)
    // Any session's agent at work in the browser.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    // The sessions whose agent is at work in the browser ("" = the draft).
    Q_PROPERTY(QStringList activeSessions READ activeSessions NOTIFY activeChanged)
    // The app can show a browser (Qt WebEngine is there): a closed panel is opened for the
    // agent, so its tools stay available after the user closed it.
    Q_PROPERTY(bool openable READ openable WRITE setOpenable NOTIFY attachedChanged)

public:
    explicit BrowserBridge(QObject *parent = nullptr);

    bool available() const override { return m_attached || m_openable; }
    void request(const QString &session, const QString &action, const QJsonObject &args,
                 std::function<void(const BrowserReply &)> done) override;

    // Which session's browser a session uses: a subagent and a side chat work in the one of
    // the session they belong to. Unset = the session itself.
    void setSessionResolver(std::function<QString(const QString &)> resolve)
    {
        m_resolve = std::move(resolve);
    }
    // The draft became session `id` (its first message): its browser goes with it.
    void adoptDraft(const QString &id);
    // Session `id` was deleted: its browser closes, its pending requests fail.
    void closeSession(const QString &id);

    bool attached() const { return m_attached; }
    void setAttached(bool attached);
    bool active() const { return !m_activeSessions.isEmpty(); }
    QStringList activeSessions() const { return m_activeSessions; }
    bool openable() const { return m_openable; }
    void setOpenable(bool openable);

    Q_INVOKABLE void reply(int id, bool ok, const QString &text);
    // A screenshot as the answer: stored (scaled like an attachment) off the UI thread, sent
    // to the model with the text; the text also names the file for sources that read files.
    Q_INVOKABLE void replyImage(int id, const QVariant &image, const QString &text);
    void setImageDir(const QString &dir) { m_imageDir = dir; }
    // Dev (--open panel:browser:agent): a request through the same path the tools use,
    // the answer printed to the log. pendingCount() lets the demo wait for it.
    Q_INVOKABLE void devRequest(const QString &session, const QString &action,
                                const QVariantMap &args);
    Q_INVOKABLE int pendingCount() const { return int(m_pending.size()); }

    // What the sessions' browsers keep on disk (tabs, profiles), for the panel: see
    // BrowserStore. A renamed or deleted session's entry follows it by itself.
    BrowserStore &store() { return m_store; }
    Q_INVOKABLE QVariantMap savedTabs(const QString &session) const
    {
        return m_store.tabs(session);
    }
    Q_INVOKABLE void saveTabs(const QString &session, const QVariantMap &state)
    {
        m_store.setTabs(session, state);
    }
    Q_INVOKABLE QVariantMap profileFor(const QString &session) { return m_store.profile(session); }

    int timeoutMs = 20000;     // opening a page may take a while
    int openTimeoutMs = 15000; // the panel coming up for a request while it was closed
    int activeLingerMs = 3000; // a session stays active this long after its last request

signals:
    void attachedChanged();
    void activeChanged();
    void requested(int id, const QString &session, const QString &action, const QVariantMap &args);
    // A request came while no panel is attached: the UI opens the browser (minimized).
    void openRequested();
    void sessionRenamed(const QString &from, const QString &to);
    void sessionClosed(const QString &session);

private:
    void finish(int id, const BrowserReply &reply);
    void updateActive();

    struct Pending {
        QString session;
        std::function<void(const BrowserReply &)> done;
        QTimer *timer = nullptr;
    };
    QHash<int, Pending> m_pending;
    BrowserStore m_store;
    int m_nextId = 1;
    bool m_openable = false;
    std::function<QString(const QString &)> m_resolve;
    // Requests waiting for the panel to come up (openRequested).
    struct Waiting {
        QString session;
        QString action;
        QJsonObject args;
        std::function<void(const BrowserReply &)> done;
    };
    QList<Waiting> m_waiting;
    QTimer m_openWait;
    bool m_attached = false;
    QStringList m_activeSessions;
    QHash<QString, qint64> m_lingerUntil; // session → until when it stays active (clock ms)
    QElapsedTimer m_clock;
    QTimer m_linger;
    QString m_imageDir;
};

} // namespace skyrix
