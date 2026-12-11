#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;

namespace skyrix {

class ISecretStore;

namespace github {
// OAuth App of Skyrix Code (device flow enabled). Public by design: the device flow has
// no client secret. Empty: only a personal access token can connect.
inline constexpr char kClientId[] = "";
// What the agent may do with the account: clone and push to repositories, read the user.
inline constexpr char kScopes[] = "repo read:user";
} // namespace github

// The user's GitHub account (Settings → Connections): signs in with the OAuth device flow
// (a code the user approves on github.com) or a personal access token, keeps the token in
// the system's secret store and knows who is signed in.
class GitHubAccount : public QObject {
    Q_OBJECT
    // "signedOut", "connecting" (waiting for the user to approve the code) or "signedIn".
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString userCode READ userCode NOTIFY changed)
    Q_PROPERTY(QString verificationUrl READ verificationUrl NOTIFY changed)
    Q_PROPERTY(QString login READ login NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    // The avatar as a data: URL (QML loads nothing from the network itself).
    Q_PROPERTY(QString avatar READ avatar NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool deviceFlowAvailable READ deviceFlowAvailable CONSTANT)
    Q_PROPERTY(bool secureStorageAvailable READ secureStorageAvailable CONSTANT)
    // The user's repositories, most recently pushed first:
    // [{fullName, name, owner, description, private, time, defaultBranch}]
    Q_PROPERTY(QVariantList repos READ repos NOTIFY reposChanged)
    Q_PROPERTY(bool reposLoading READ reposLoading NOTIFY reposChanged)
    Q_PROPERTY(QString reposError READ reposError NOTIFY reposChanged)
    // The repository being cloned ("" when none) and how far it got (0..1).
    Q_PROPERTY(QString cloning READ cloning NOTIFY cloneChanged)
    Q_PROPERTY(double cloneProgress READ cloneProgress NOTIFY cloneChanged)
    Q_PROPERTY(QString cloneError READ cloneError NOTIFY cloneChanged)

public:
    using OpenUrl = std::function<void(const QString &)>;
    using CopyText = std::function<void(const QString &)>;

    GitHubAccount(QNetworkAccessManager *nam, ISecretStore *secrets,
                  QString clientId = QString::fromLatin1(github::kClientId),
                  QString webBase = QStringLiteral("https://github.com"),
                  QString apiBase = QStringLiteral("https://api.github.com"),
                  QObject *parent = nullptr);

    QString state() const { return m_state; }
    bool busy() const { return m_busy; }
    QString userCode() const { return m_userCode; }
    QString verificationUrl() const { return m_verificationUrl; }
    QString login() const { return m_login; }
    QString name() const { return m_name; }
    QString avatar() const { return m_avatar; }
    QString error() const { return m_error; }
    // Browser sign-in: Skyrix's own OAuth App, else the GitHub CLI's web login.
    bool deviceFlowAvailable() const { return !m_clientId.isEmpty() || !m_ghProgram.isEmpty(); }
    bool secureStorageAvailable() const;
    QVariantList repos() const { return m_repos; }
    bool reposLoading() const { return m_reposLoading; }
    QString reposError() const { return m_reposError; }
    QString cloning() const { return m_cloning; }
    double cloneProgress() const { return m_cloneProgress; }
    QString cloneError() const { return m_cloneError; }
    // Where repositories are cloned (default: Documents/GitHub, as GitHub Desktop does).
    QString cloneRoot() const { return m_cloneRoot; }
    void setCloneRoot(const QString &dir) { m_cloneRoot = dir; }
    // The folder `name` goes to under `root`: the existing clone of `fullName`, else a free
    // name ("app", "app-2", …).
    static QString cloneTarget(const QString &root, const QString &name, const QString &fullName);

    // For git and the API (empty when signed out).
    QString token() const { return m_token; }
    QString apiBase() const { return m_apiBase; }

    // Starts the device flow: a code to approve on github.com (copied and shown).
    Q_INVOKABLE void signIn();
    // Copies the code and opens the page where the user enters it.
    Q_INVOKABLE void openVerification();
    Q_INVOKABLE void cancel();
    // Opens github.com where a personal access token with the needed scopes is made.
    Q_INVOKABLE void openTokenPage();
    // Dev hook (--open connections:code): the code step without the network.
    Q_INVOKABLE void previewCode();
    // Dev hook: signed in with sample repositories, one being cloned.
    Q_INVOKABLE void previewRepos();
    // Connects with a personal access token (checked with GitHub first).
    Q_INVOKABLE void useToken(const QString &token);
    Q_INVOKABLE void signOut();
    // Fetches the repository list (up to 300, newest push first).
    Q_INVOKABLE void loadRepos();
    // Clones `fullName` (or opens its existing clone); cloned(path) follows.
    Q_INVOKABLE void cloneRepo(const QString &fullName);
    Q_INVOKABLE void cancelClone();

    void setOpenUrl(OpenUrl open) { m_open = std::move(open); }
    void setCopyText(CopyText copy) { m_copy = std::move(copy); }
    // Tests: the shortest wait between polls (GitHub asks for its own interval, 5 s).
    void setMinPollMs(int ms) { m_minPollMs = ms; }
    // The GitHub CLI used for the browser sign-in when there is no client id (empty: none).
    void setGhProgram(const QString &program) { m_ghProgram = program; }

signals:
    void changed();
    void reposChanged();
    void cloneChanged();
    void cloned(const QString &path);

private:
    static constexpr auto kSecretName = "github/account";
    QNetworkReply *postForm(const QString &url, const QList<QPair<QString, QString>> &form);
    QNetworkReply *getApi(const QString &path, const QString &token);
    void poll(int generation);
    void schedulePoll(int generation);
    // Checks the token with GitHub (/user); on success stores it and signs in.
    void adopt(const QString &token, bool store);
    void loadAvatar(const QString &url, int generation);
    void fail(const QString &message);
    void setState(const QString &state);
    void loadReposPage(int page, int generation, QVariantList acc);
    void finishClone(const QString &path, const QString &error);
    // Browser sign-in through `gh auth login --web`, then `gh auth token`.
    void signInWithGh();
    void stopGh();

    QNetworkAccessManager *m_nam;
    ISecretStore *m_secrets;
    QString m_clientId, m_webBase, m_apiBase;
    OpenUrl m_open;
    CopyText m_copy;
    int m_minPollMs = 5000;

    QString m_state = QStringLiteral("signedOut");
    bool m_busy = false;
    int m_generation = 0; // bumped by cancel/sign-out: late replies are ignored
    QString m_deviceCode, m_userCode, m_verificationUrl;
    int m_intervalMs = 5000;
    qint64 m_expiresAt = 0;
    QString m_token, m_login, m_name, m_avatar, m_error;
    QVariantList m_repos;
    QHash<QString, QString> m_cloneUrls; // fullName -> clone URL
    bool m_reposLoading = false;
    QString m_reposError;
    QString m_cloneRoot;
    QString m_cloning, m_cloneError, m_cloneTarget;
    double m_cloneProgress = 0;
    QProcess *m_cloneProc = nullptr;
    QString m_ghProgram;
    QProcess *m_ghProc = nullptr;
};

} // namespace skyrix
