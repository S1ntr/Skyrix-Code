#pragma once

#include <QJsonArray>

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QProcessEnvironment>
#include <QSet>
#include <QTimer>
#include <QVariantList>

#include "core/AccountStore.h"
#include "core/CliInstaller.h"
#include "providers/acp/PlanLimits.h"

class QNetworkAccessManager;

namespace skyrix {

class ISecretStore;

// How Skyrix drives one service's official CLI. Only what the CLI documents.
struct AgentService {
    QString id;
    QString name;
    QString logo;
    QString binary;    // executable name on PATH
    QString configEnv; // env var that points the CLI at an account's config folder…
    QStringList loginArgs;
    QStringList statusArgs; // must print JSON with loggedIn/email/subscriptionType
    QStringList logoutArgs;
    bool supported = false; // multi-account flow verified for this CLI
    // Variables that would make the CLI sign in some other way (API key, gateway,
    // cloud) instead of the account folder: removed from its environment. Only the
    // names are touched, never the values.
    QStringList clearEnv;
    QString configSub; // …or at this folder inside it ("" = the folder itself)
    // Works without signing in too (OpenCode's free models): a new account is usable at
    // once, signing in (a paid plan) is the user's choice.
    bool loginOptional = false;
    // The CLI keeps its sign-in for the whole system (Antigravity: the OS keychain), not in
    // the account's folder: one account, signing out is left to the CLI itself.
    bool sharedLogin = false;
    // How Skyrix learns an account's state: `claude auth status` + its control protocol,
    // `codex app-server`, or the files the CLI keeps in the account's folder.
    enum class Probe { Claude, Codex, Gemini, OpenCode, Antigravity } probe = Probe::Claude;
};

// Settings → Agent accounts. Several accounts per service, one active; signing in
// runs the official CLI's login in its own console with the account's config
// folder. Status (signed in, email, plan) comes from the CLI's `auth status`.
class AccountsController : public QObject {
    Q_OBJECT
    // [{id, name, logo, installed, supported, setup: {state: "" | installing | failed,
    //   message}, accounts: [{id, label, email, plan,
    //   signedIn, active, busy, fiveHour, weekly, fiveHourResets, weeklyResets}]}]
    Q_PROPERTY(QVariantList services READ services NOTIFY changed)
    // Active account per service (status bar): {service: {id, label, email, plan,
    //   signedIn, fiveHour, weekly, fiveHourResets, weeklyResets, monthly, monthlyResets,
    //   limitsKey (a key to ask for the limits with is saved), limitsError}}; absent = none.
    Q_PROPERTY(QVariantMap active READ activeAccounts NOTIFY changed)
    // Email addresses shown masked everywhere (Settings → Appearance); stored in settings.
    Q_PROPERTY(bool hideEmails READ hideEmails WRITE setHideEmails NOTIFY hideEmailsChanged)
    // Automatic switch by plan usage (Settings → Advanced), per service:
    // {service: {enabled, threshold (percent), supported (the CLI reports usage),
    //   accounts (signed in), current / next: {label, peak (0..1, < 0 unknown)} | absent,
    //   exhausted,
    //   last: {at, from, to} | absent}}.
    Q_PROPERTY(QVariantMap autoSwitch READ autoSwitch NOTIFY changed)

public:
    // True when `after` (models a CLI reported) lists only models of `before` (stored JSON),
    // and fewer of them.
    static bool shrunk(const QString &before, const QJsonArray &after);
    AccountsController(QString dbConnection, QString dataDir, QObject *parent = nullptr);

    QVariantList services() const;
    QVariantMap activeAccounts() const;
    bool hideEmails() const { return m_hideEmails; }
    void setHideEmails(bool on);
    static QList<AgentService> serviceSpecs();

    // Creates an account and opens the service's sign-in. Returns its id.
    Q_INVOKABLE QString addAccount(const QString &service);
    Q_INVOKABLE void signIn(const QString &id);
    Q_INVOKABLE void refresh(const QString &id);
    Q_INVOKABLE void refreshAll();
    // Asks the CLI for plan limits and models of every signed-in account (no turn, no
    // quota). Cheap to call often: an account is asked at most every 30 s.
    Q_INVOKABLE void refreshInfo();
    Q_INVOKABLE void setActive(const QString &id);
    // Turns the automatic switch of `service` on or off at `threshold` percent of the
    // 5-hour or weekly window of its active account.
    Q_INVOKABLE void setAutoSwitch(const QString &service, bool enabled, int threshold);
    // A turn just failed because the active account's plan limit ran out: with switching by
    // usage on, the least used other signed-in account becomes active right away (its
    // usage not known lately counts as half used). Returns its name, empty when switching
    // is off or no other account is left.
    QString displayName(const AgentAccount &a) const;
    // `used`: the account whose limit it was; empty = the active one. When the user has
    // switched away from it already, the active account is the one that takes over.
    QString failOver(const QString &service, const QString &used = {});
    QVariantMap autoSwitch() const;
    // Whether the service's CLI reports plan usage (only then it can switch by it).
    static bool reportsUsage(const QString &service);
    // A switched-to account starts this far under the threshold (no switching back and
    // forth around it); usage older than kUsageFreshMs is asked again first.
    static constexpr int kSwitchMarginPercent = 5;
    static constexpr int kUsageFreshMs = 20 * 60 * 1000;
    // Installs the service's official CLI (and Node.js when its npm package needs it), then
    // starts signing in, so the service is ready to use. Progress is in services[].setup.
    Q_INVOKABLE void install(const QString &service);
    Q_INVOKABLE void rename(const QString &id, const QString &label);
    // Signs the CLI out of this account (official logout) and deletes its folder.
    Q_INVOKABLE void removeAccount(const QString &id);

    std::optional<AgentAccount> activeAccount(const QString &service) const;
    QString executable(const QString &service) const; // resolved path, empty if missing
    QProcessEnvironment environmentFor(const AgentAccount &a) const;
    // Plan limits reported by the CLI while it runs a turn (0..1, < 0 unknown).
    void reportUsage(const QString &accountId, double fiveHour, double weekly,
                     const QDateTime &fiveHourResets, const QDateTime &weeklyResets);

    // Dev only (--demo-usage): sample accounts for screenshots (no real sign-in).
    void seedDemo();

    // Tests: a fake CLI, and login without a new console window.
    void setExecutableOverride(const QString &service, const QString &path)
    {
        m_overrides[service] = path;
    }
    // Dev runs with sample accounts: never ask a CLI by itself.
    void setInfoEnabled(bool on) { m_infoEnabled = on; }
    // OpenCode tells a Go plan's limits only to its API key: kept in the secret store.
    void setLimitsSource(QNetworkAccessManager *nam, ISecretStore *secrets,
                         const QString &goBaseUrl = QStringLiteral("https://opencode.ai"));
    // Saves the key the limits of an OpenCode account are asked with (empty = forgets it) and
    // asks for them. Returns why it could not be saved, empty = saved.
    Q_INVOKABLE QString setLimitsKey(const QString &id, const QString &key);
    // While paused (Skyrix is not the active app) the regular checks wait: each starts a CLI.
    void setPaused(bool paused);
    void setLoginInNewConsole(bool on) { m_newConsole = on; }

    // The limit level (80 or 95 %) a window's use crossed going from `before` to `after`
    // (0..1, < 0 unknown), else 0.
    static int crossedLevel(double before, double after);

signals:
    void changed();
    void hideEmailsChanged();
    void activeChanged(const QString &service);
    // The active account of `service` has used `percent` (80 or 95) of a plan window
    // (window = "fiveHour" | "weekly"); `resets` = ISO time it empties again (may be empty).
    void limitWarning(const QString &service, const QString &window, int percent,
                      const QString &resets);
    // The active account of `service` reached the automatic switch threshold and `to`
    // took over from the next turn on (`window`: "fiveHour" | "weekly", `percent` used).
    void autoSwitched(const QString &service, const QString &serviceName, const QString &from,
                      const QString &to, const QString &window, int percent);
    // It reached the threshold, and no other signed-in account is under it: nothing was
    // switched. `resets` = ISO time the first of them is under it again (may be empty).
    void autoSwitchExhausted(const QString &service, const QString &serviceName, int threshold,
                             const QString &resets);

private:
    std::optional<AgentService> spec(const QString &service) const;
    void probeCodex(const QString &id, bool status);
    void probeFiles(const QString &id, AgentService::Probe probe);
    QVariantMap accountInfo(const AgentAccount &a) const;
    void requestGoLimits(const QString &id);
    QNetworkAccessManager *m_nam = nullptr;
    ISecretStore *m_secrets = nullptr;
    QString m_goBaseUrl;
    struct GoLimits {
        bool key = false; // one is saved
        double monthly = -1;
        QDateTime monthlyResets;
        QString error;
        QDateTime askedAt;
    };
    QHash<QString, GoLimits> m_go; // account id → what the database does not keep
    void setBusy(const QString &id, const QString &state);
    // After an install plan ran: the CLI ready (an account to use), finished once more when
    // its program is missing (`repaired`: that was tried already), or the failure shown.
    void installFinished(const QString &service, const InstallPlan &plan, bool ok,
                         const QString &message, bool repaired);
    void requestInfo(const QString &id, bool force);
    void loadAutoSwitch();
    void checkAutoSwitch(const QString &service);
    bool usageFresh(const QString &id) const;

    struct AutoSwitchSetting {
        bool enabled = false;
        int threshold = 90;
    };
    QHash<QString, AutoSwitchSetting> m_autoSwitch; // service → setting
    QHash<QString, QDateTime> m_usageAt;            // account id → last usage report
    QHash<QString, QDateTime> m_staleAsked;         // service → asked stale accounts again
    QSet<QString> m_exhaustedShown;                 // services told "all used up"
    QHash<QString, QVariantMap> m_lastSwitch;       // service → {at, from, to}

    AccountStore m_store;
    QString m_dataDir;
    QHash<QString, QString> m_busy; // account id → signing-in | checking | removing
    QHash<QString, QString> m_overrides;
    CliInstaller m_installer;
    QHash<QString, QVariantMap> m_setup; // service → {state, message} while / after installing
    bool m_newConsole = true;
    bool m_hideEmails = false;
    bool m_infoEnabled = true;
    QHash<QString, QDateTime> m_infoAt; // account id → last asked
    bool m_paused = false;
    bool m_missed = false; // a check was due while paused
    // Answers that listed fewer models on the same plan, waiting for a second opinion.
    QHash<QString, int> m_shrunk;
    static constexpr int kInfoStaggerMs = 1500;
    static constexpr int kRecheckMs = 60 * 1000;
    QTimer m_infoTimer;
    mutable QHash<QString, std::pair<QString, QElapsedTimer>> m_exeCache; // service → path, age
    // npm's shim of a service's program that points at nothing (its install did not finish).
    mutable QHash<QString, QString> m_brokenShim;
};

} // namespace skyrix
