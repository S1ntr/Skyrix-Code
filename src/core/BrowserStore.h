#pragma once

#include <QHash>
#include <QLockFile>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <functional>
#include <memory>

namespace skyrix {

// What each session's browser keeps on disk, so it is the same after a restart or a crash:
// its open tabs (an index written whole on every change) and its web profile (cookies,
// logins, site storage; a folder Chromium writes). Every session has a profile of its own.
//
//   <root>/sessions.json       session id ("" = the draft) → profile and tabs
//   <root>/profiles/<id>/      the profiles
//   <root>/lock                the running app that uses them
//
// Only one running app uses them: a second one (or an unset root) gets persistent() ==
// false and browsers that live in memory.
class BrowserStore {
public:
    BrowserStore() = default;

    // Takes the folder and reads the index. False when another running app has it.
    bool open(const QString &root);
    bool persistent() const { return m_lock != nullptr; }

    // The session's tabs as saved: {tabs: [{url, title, agent, width, height}], current};
    // empty when it has none.
    QVariantMap tabs(const QString &session) const;
    void setTabs(const QString &session, const QVariantMap &state);

    // The session's web profile, made when it has none: {name, path}; empty when nothing
    // is kept on disk.
    QVariantMap profile(const QString &session);

    // The draft became a session: its tabs and profile are that session's.
    void rename(const QString &from, const QString &to);
    // The session is gone. Its profile folder goes with the next cleanup(): Chromium may
    // still have it open.
    void remove(const QString &session);
    // Forgets sessions that `exists` does not know and deletes the profiles nobody has
    // (off the calling thread).
    void cleanup(const std::function<bool(const QString &)> &exists);

private:
    struct Entry {
        QString profile; // folder name
        QVariantMap tabs;
    };
    void write() const;

    QString m_root;
    std::unique_ptr<QLockFile> m_lock;
    QHash<QString, Entry> m_entries;
};

} // namespace skyrix
