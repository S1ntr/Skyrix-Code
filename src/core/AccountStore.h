#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

#include <optional>

namespace skyrix {

// A subscription account of an agent service (Claude, Codex, …). Each account has
// its own configuration folder for the service's official CLI, so several
// accounts stay signed in side by side. Skyrix never reads the credentials in
// that folder; status comes from the CLI's own `auth status` output.
struct AgentAccount {
    QString id;
    QString service;   // claude | codex | gemini | opencode | antigravity
    QString label;     // user's description, e.g. "Work (Max)"
    QString configDir; // absolute
    QString email;     // as reported by the CLI
    QString plan;      // subscription type / tier as reported by the CLI
    bool signedIn = false;
    bool active = false; // the account this service uses now (one per service)
    QDateTime createdAt;
    QDateTime checkedAt;
    // Plan limits as last reported by the CLI (0..1, < 0 unknown).
    double fiveHour = -1;
    double weekly = -1;
    QDateTime fiveHourResets;
    QDateTime weeklyResets;
    QString models; // JSON array as last reported by the CLI
};

// An email address that cannot be read or guessed: first letter of the name and of the
// domain, the top-level domain, the rest as a fixed number of asterisks (the real length
// shows nothing either). "jane.doe@example.com" → "j*****@e*****.com". Text that is no
// address comes back as it is.
QString maskEmail(const QString &email);
// Every address inside `text` masked (a label the user typed may hold one).
QString maskEmailsIn(const QString &text);

// Reads the accounts once and keeps them: they are asked for many times whenever another
// session shows. A change made through any store has all of them read again.
class AccountStore {
public:
    explicit AccountStore(QString connectionName);
    QString connectionName() const { return m_conn; }

    QList<AgentAccount> accounts(const QString &service = {}) const; // creation order
    std::optional<AgentAccount> account(const QString &id) const;
    std::optional<AgentAccount> active(const QString &service) const;
    bool add(const AgentAccount &a);
    bool update(const AgentAccount &a);
    bool remove(const QString &id);
    // Makes `id` the only active account of its service.
    bool setActive(const QString &id);

private:
    const QList<AgentAccount> &all() const;

    QString m_conn;
    mutable QList<AgentAccount> m_all; // creation order
    mutable int m_seen = 0;            // the change it was read after (0 = never)
};

} // namespace skyrix
