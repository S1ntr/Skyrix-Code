#include "core/BrowserStore.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QThreadPool>
#include <QUuid>

namespace skyrix {

namespace {

// An address longer than this (a page in a data: URL) is not worth keeping.
constexpr qsizetype kMaxUrl = 16384;

QVariantMap cleanTabs(const QVariantMap &state)
{
    QVariantList tabs;
    bool any = false;
    for (const QVariant &v : state.value(QStringLiteral("tabs")).toList()) {
        const QVariantMap t = v.toMap();
        QString url = t.value(QStringLiteral("url")).toString();
        if (url.size() > kMaxUrl)
            url.clear();
        any = any || !url.isEmpty();
        tabs.append(QVariantMap{{"url", url},
                                {"title", t.value(QStringLiteral("title")).toString().left(300)},
                                {"agent", t.value(QStringLiteral("agent")).toBool()},
                                {"width", t.value(QStringLiteral("width")).toInt()},
                                {"height", t.value(QStringLiteral("height")).toInt()}});
    }
    if (!any)
        return {}; // only empty tabs: the same as a browser nobody used
    const int last = int(tabs.size()) - 1;
    return {{"tabs", tabs},
            {"current", qBound(0, state.value(QStringLiteral("current")).toInt(), last)}};
}

} // namespace

bool BrowserStore::open(const QString &root)
{
    m_entries.clear();
    m_lock.reset();
    if (root.isEmpty() || !QDir().mkpath(root + QStringLiteral("/profiles")))
        return false;
    auto lock = std::make_unique<QLockFile>(root + QStringLiteral("/lock"));
    // Held as long as the app runs; one left by a crashed app is found to be dead.
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0))
        return false;
    m_lock = std::move(lock);
    m_root = QDir::cleanPath(root);
    QFile f(m_root + QStringLiteral("/sessions.json"));
    if (!f.open(QIODevice::ReadOnly))
        return true;
    const QJsonObject sessions =
        QJsonDocument::fromJson(f.readAll()).object().value("sessions").toObject();
    for (auto it = sessions.begin(); it != sessions.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        Entry e;
        // A folder name of ours, never a path out of profiles/.
        if (const QUuid id(o.value("profile").toString()); !id.isNull())
            e.profile = id.toString(QUuid::WithoutBraces);
        e.tabs = cleanTabs(o.value("browser").toObject().toVariantMap());
        if (!e.profile.isEmpty() || !e.tabs.isEmpty())
            m_entries.insert(it.key(), e);
    }
    return true;
}

QVariantMap BrowserStore::tabs(const QString &session) const
{
    return m_entries.value(session).tabs;
}

void BrowserStore::setTabs(const QString &session, const QVariantMap &state)
{
    if (!persistent())
        return;
    const QVariantMap next = cleanTabs(state);
    const auto it = m_entries.find(session);
    if (it == m_entries.end()) {
        if (next.isEmpty())
            return;
        m_entries.insert(session, {{}, next});
    } else {
        if (it->tabs == next)
            return;
        it->tabs = next;
    }
    write();
}

QVariantMap BrowserStore::profile(const QString &session)
{
    if (!persistent())
        return {};
    Entry &e = m_entries[session];
    if (e.profile.isEmpty()) {
        e.profile = QUuid::createUuid().toString(QUuid::WithoutBraces);
        write();
    }
    const QString path = m_root + QStringLiteral("/profiles/") + e.profile;
    QDir().mkpath(path);
    return {{"name", e.profile}, {"path", path}};
}

void BrowserStore::rename(const QString &from, const QString &to)
{
    if (from == to || !m_entries.contains(from))
        return;
    m_entries.insert(to, m_entries.take(from));
    write();
}

void BrowserStore::remove(const QString &session)
{
    if (m_entries.remove(session) > 0)
        write();
}

void BrowserStore::cleanup(const std::function<bool(const QString &)> &exists)
{
    if (!persistent())
        return;
    QSet<QString> used;
    bool changed = false;
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (!it.key().isEmpty() && !exists(it.key())) {
            it = m_entries.erase(it);
            changed = true;
            continue;
        }
        used.insert(it->profile);
        ++it;
    }
    if (changed)
        write();
    // Listed now: a profile made from here on is never among them.
    const QString dir = m_root + QStringLiteral("/profiles/");
    QStringList gone;
    for (const QString &name : QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (!used.contains(name) && !QUuid(name).isNull())
            gone.append(dir + name);
    if (!gone.isEmpty())
        QThreadPool::globalInstance()->start([gone] {
            for (const QString &path : gone)
                QDir(path).removeRecursively();
        });
}

void BrowserStore::write() const
{
    if (!persistent())
        return;
    QJsonObject sessions;
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it)
        sessions.insert(it.key(), QJsonObject{{"profile", it->profile},
                                              {"browser", QJsonObject::fromVariantMap(it->tabs)}});
    // Whole or not at all: a crash while writing leaves the last good index.
    QSaveFile f(m_root + QStringLiteral("/sessions.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{"version", 1}, {"sessions", sessions}})
                    .toJson(QJsonDocument::Compact));
        if (f.commit())
            return;
    }
    qWarning("The browser's tabs could not be saved: %s", qPrintable(f.errorString()));
}

} // namespace skyrix
