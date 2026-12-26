#include "app/AccountsController.h"

#include <QSet>

#include <QElapsedTimer>

#include "core/SessionStore.h"
#include "platform/SecretStore.h"
#include "providers/acp/AcpProvider.h"
#include "providers/claude_cli/CliInfo.h"
#include "providers/codex_cli/CodexInfo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace skyrix {

QList<AgentService> AccountsController::serviceSpecs()
{
    QList<AgentService> s;
    // Verified against `claude --help` / `claude auth --help` (Claude Code 2.1).
    s.append({QStringLiteral("claude"),
              QStringLiteral("Claude"),
              QStringLiteral("claude-color"),
              QStringLiteral("claude"),
              QStringLiteral("CLAUDE_CONFIG_DIR"),
              {QStringLiteral("auth"), QStringLiteral("login"), QStringLiteral("--claudeai")},
              {QStringLiteral("auth"), QStringLiteral("status"), QStringLiteral("--json")},
              {QStringLiteral("auth"), QStringLiteral("logout")},
              true,
              {QStringLiteral("ANTHROPIC_API_KEY"), QStringLiteral("ANTHROPIC_AUTH_TOKEN"),
               QStringLiteral("CLAUDE_CODE_OAUTH_TOKEN"), QStringLiteral("ANTHROPIC_BASE_URL"),
               QStringLiteral("CLAUDE_CODE_USE_BEDROCK"), QStringLiteral("CLAUDE_CODE_USE_VERTEX"),
               QStringLiteral("CLAUDE_CODE_USE_FOUNDRY"), QStringLiteral("CLAUDECODE")}});
    // Verified against `codex login --help` and `codex app-server` (Codex CLI 0.174): the
    // account lives in CODEX_HOME; status and plan limits come from the app-server.
    {
        AgentService c{QStringLiteral("codex"),
                       QStringLiteral("ChatGPT (Codex)"),
                       QStringLiteral("openai"),
                       QStringLiteral("codex"),
                       QStringLiteral("CODEX_HOME"),
                       {QStringLiteral("login")},
                       {},
                       {QStringLiteral("logout")},
                       true,
                       {QStringLiteral("OPENAI_API_KEY"), QStringLiteral("CODEX_API_KEY"),
                        QStringLiteral("OPENAI_BASE_URL")}};
        c.probe = AgentService::Probe::Codex;
        s.append(c);
    }
    // Gemini CLI 0.72: GEMINI_CLI_HOME replaces the home folder (its .gemini lives there);
    // signing in happens in the CLI itself (it asks on first start), the account is in
    // .gemini/google_accounts.json.
    {
        AgentService g{QStringLiteral("gemini"),
                       QStringLiteral("Gemini"),
                       QStringLiteral("gemini-color"),
                       QStringLiteral("gemini"),
                       QStringLiteral("GEMINI_CLI_HOME"),
                       {},
                       {},
                       {},
                       true,
                       {QStringLiteral("GEMINI_API_KEY"), QStringLiteral("GOOGLE_API_KEY"),
                        QStringLiteral("GOOGLE_GENAI_USE_VERTEXAI"),
                        QStringLiteral("GOOGLE_GENAI_USE_GCA"),
                        QStringLiteral("GOOGLE_APPLICATION_CREDENTIALS")}};
        g.probe = AgentService::Probe::Gemini;
        s.append(g);
    }
    // OpenCode 2.3: its data folder (credentials, sessions) follows XDG_DATA_HOME; the auth
    // commands run with --standalone so the shared background service is not asked.
    {
        AgentService o{
            QStringLiteral("opencode"),
            QStringLiteral("OpenCode (Free / Go / Zen)"),
            QStringLiteral("opencode"),
            QStringLiteral("opencode"),
            QStringLiteral("XDG_DATA_HOME"),
            {QStringLiteral("auth"), QStringLiteral("login"), QStringLiteral("--standalone")},
            {},
            {},
            true};
        o.configSub = QStringLiteral("data");
        o.probe = AgentService::Probe::OpenCode;
        o.loginOptional = true; // its free models run without an account
        s.append(o);
    }
    // Antigravity CLI 1.5 (`agy`), Google's successor of Gemini CLI for personal accounts,
    // free tier included. `agy acp --login` signs in (Google, in the browser); the sign-in is
    // kept in the OS keychain, so there is one account. Whether it is signed in and its plan
    // come from an ACP session (`_meta.antigravity.tier`); `--gemini-dir` gives it the
    // account's folder for its settings, skills and history.
    {
        AgentService a{QStringLiteral("antigravity"),
                       QStringLiteral("Antigravity"),
                       QStringLiteral("antigravity-color"),
                       QStringLiteral("agy"),
                       QString(),
                       {QStringLiteral("acp"), QStringLiteral("--login")},
                       {},
                       {},
                       true,
                       {QStringLiteral("GEMINI_API_KEY"), QStringLiteral("GOOGLE_API_KEY"),
                        QStringLiteral("GOOGLE_GENAI_USE_VERTEXAI"),
                        QStringLiteral("GOOGLE_GENAI_USE_GCA"),
                        QStringLiteral("GOOGLE_APPLICATION_CREDENTIALS")}};
        a.probe = AgentService::Probe::Antigravity;
        a.sharedLogin = true;
        s.append(a);
    }
    return s;
}

AccountsController::AccountsController(QString dbConnection, QString dataDir, QObject *parent)
    : QObject(parent), m_store(std::move(dbConnection)), m_dataDir(std::move(dataDir))
{
    // The plan is used elsewhere too (other apps, other computers).
    m_infoTimer.setInterval(5 * 60 * 1000);
    connect(&m_infoTimer, &QTimer::timeout, this, &AccountsController::refreshInfo);
    m_infoTimer.start();
    m_hideEmails =
        SessionStore(m_store.connectionName()).setting(QStringLiteral("privacy.hideEmails")) ==
        QLatin1String("1");
    loadAutoSwitch();
}

void AccountsController::setHideEmails(bool on)
{
    if (on == m_hideEmails)
        return;
    m_hideEmails = on;
    SessionStore(m_store.connectionName())
        .setSetting(QStringLiteral("privacy.hideEmails"),
                    on ? QStringLiteral("1") : QStringLiteral("0"));
    emit hideEmailsChanged();
    emit changed();
}

std::optional<AgentService> AccountsController::spec(const QString &service) const
{
    for (const AgentService &s : serviceSpecs())
        if (s.id == service)
            return s;
    return std::nullopt;
}

QString AccountsController::executable(const QString &service) const
{
    if (m_overrides.contains(service))
        return m_overrides.value(service);
    // Searching PATH costs milliseconds and the UI asks often: once a minute is enough
    // (a CLI installed meanwhile shows up then).
    const auto cached = m_exeCache.constFind(service);
    if (cached != m_exeCache.cend() && cached->second.isValid() && cached->second.elapsed() < 60000)
        return cached->first;
    const auto s = spec(service);
    QString path = s ? QStandardPaths::findExecutable(s->binary) : QString();
    // Installed, but this process's PATH predates it (installed by Skyrix, or Skyrix started
    // before the installer updated PATH): the folders its installer uses.
    if (s && path.isEmpty()) {
        const QStringList dirs = CliInstaller::binDirs(service, InstallHost::current());
        path = QStandardPaths::findExecutable(s->binary, dirs);
        if (!path.isEmpty())
            CliInstaller::addToPath(dirs);
    }
    // npm's shim of a native program: the program itself (no cmd.exe between), and a shim
    // whose program is missing (its install did not finish) counts as not installed, so
    // Settings offers to install it again instead of an account that never answers.
    m_brokenShim.remove(service);
    if (const QString target = CliInstaller::shimTarget(path); !target.isEmpty()) {
        if (CliInstaller::isProgram(target)) {
            path = QDir::toNativeSeparators(target);
        } else {
            m_brokenShim.insert(service, path);
            path.clear();
        }
    }
    QElapsedTimer t;
    t.start();
    m_exeCache.insert(service, {path, t});
    return path;
}

QProcessEnvironment AccountsController::environmentFor(const AgentAccount &a) const
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (const auto s = spec(a.service)) {
        for (const QString &name : s->clearEnv)
            env.remove(name);
        if (!s->configEnv.isEmpty())
            env.insert(s->configEnv,
                       QDir::toNativeSeparators(
                           s->configSub.isEmpty() ? a.configDir
                                                  : a.configDir + QLatin1Char('/') + s->configSub));
        // OpenCode's config (its skills, plugins, agents) is the account's own as well: from
        // it only the models come (the user's rule), the rest is Skyrix's.
        if (a.service == QLatin1String("opencode"))
            env.insert(QStringLiteral("XDG_CONFIG_HOME"),
                       QDir::toNativeSeparators(a.configDir + QStringLiteral("/config")));
    }
    return env;
}

namespace {

// `hide`: addresses masked (Settings → Appearance), the real ones never reach the UI. The
// label to edit leaves a masked address out rather than saving the stars over it.
QVariantMap accountMap(const AgentAccount &a, bool hide)
{
    // A window that has reset since the last report starts empty.
    const QDateTime now = QDateTime::currentDateTime();
    const auto used = [&now](double value, const QDateTime &resets) {
        return value > 0 && resets.isValid() && resets <= now ? 0.0 : value;
    };
    return QVariantMap{
        {"id", a.id},
        {"label", hide ? maskEmailsIn(a.label) : a.label},
        {"editLabel", hide && maskEmailsIn(a.label) != a.label ? QString() : a.label},
        {"email", hide ? maskEmail(a.email) : a.email},
        {"plan", a.plan},
        {"signedIn", a.signedIn},
        {"active", a.active},
        {"fiveHour", used(a.fiveHour, a.fiveHourResets)},
        {"weekly", used(a.weekly, a.weeklyResets)},
        {"fiveHourResets",
         a.fiveHourResets.isValid() ? a.fiveHourResets.toString(Qt::ISODate) : QString()},
        {"weeklyResets",
         a.weeklyResets.isValid() ? a.weeklyResets.toString(Qt::ISODate) : QString()}};
}

} // namespace

QVariantMap AccountsController::accountInfo(const AgentAccount &a) const
{
    QVariantMap m = accountMap(a, m_hideEmails);
    const GoLimits go = m_go.value(a.id);
    const bool reset =
        go.monthlyResets.isValid() && go.monthlyResets <= QDateTime::currentDateTime();
    m.insert("monthly", go.monthly > 0 && reset ? 0.0 : go.monthly);
    m.insert("monthlyResets",
             go.monthlyResets.isValid() ? go.monthlyResets.toString(Qt::ISODate) : QString());
    m.insert("limitsKey", go.key);
    m.insert("limitsError", go.error);
    return m;
}

QVariantMap AccountsController::activeAccounts() const
{
    QVariantMap out;
    for (const AgentService &s : serviceSpecs())
        if (const auto a = m_store.active(s.id))
            out.insert(s.id, accountInfo(*a));
    return out;
}

QVariantList AccountsController::services() const
{
    QVariantList out;
    for (const AgentService &s : serviceSpecs()) {
        QVariantList accounts;
        for (const AgentAccount &a : m_store.accounts(s.id)) {
            QVariantMap m = accountInfo(a);
            m.insert("busy", m_busy.value(a.id));
            accounts.append(m);
        }
        out.append(QVariantMap{
            {"id", s.id},
            {"name", s.name},
            {"logo",
             s.logo.isEmpty()
                 ? QString()
                 : QStringLiteral("qrc:/qt/qml/Skyrix/assets/providers/%1.svg").arg(s.logo)},
            {"installed", !executable(s.id).isEmpty()},
            {"supported", s.supported},
            {"setup", m_setup.value(s.id)},
            {"loginOptional", s.loginOptional},
            {"single", s.sharedLogin},
            // Every account of it has plan limits (OpenCode: only a Go plan, once known).
            {"limits", s.probe == AgentService::Probe::Claude ||
                           s.probe == AgentService::Probe::Codex ||
                           s.probe == AgentService::Probe::Antigravity},
            {"accounts", accounts}});
    }
    return out;
}

void AccountsController::install(const QString &service)
{
    const auto s = spec(service);
    if (!s || m_setup.value(service).value("state") == QLatin1String("installing"))
        return;
    const InstallHost host = InstallHost::current();
    const InstallPlan plan = CliInstaller::plan(service, host);
    m_setup.insert(service, {{"state", "installing"}, {"message", QString()}});
    emit changed();
    m_installer.install(
        plan,
        [this, service](const QString &label) {
            m_setup.insert(service, {{"state", "installing"}, {"message", label}});
            emit changed();
        },
        [this, service, plan](bool ok, const QString &message) {
            installFinished(service, plan, ok, message, false);
        });
}

void AccountsController::installFinished(const QString &service, const InstallPlan &plan, bool ok,
                                         const QString &message, bool repaired)
{
    CliInstaller::addToPath(plan.binDirs);
    m_exeCache.remove(service);
    if (ok && executable(service).isEmpty()) {
        // npm finished, but the package's program is missing (its install script did
        // not run or did not finish): run that script once more.
        const InstallPlan repair = repaired ? InstallPlan()
                                            : CliInstaller::repairPlan(m_brokenShim.value(service),
                                                                       InstallHost::current());
        if (repair.ok()) {
            m_exeCache.remove(service);
            m_installer.install(
                repair,
                [this, service](const QString &label) {
                    m_setup.insert(service, {{"state", "installing"}, {"message", label}});
                    emit changed();
                },
                [this, service, repair](bool fixed, const QString &why) {
                    installFinished(service, repair, fixed, why, true);
                });
            return;
        }
        ok = false;
        m_exeCache.remove(service); // look again next time
        if (!repair.error.isEmpty())
            return installFinished(service, plan, false, repair.error, true);
    }
    if (!ok) {
        m_setup.insert(service, {{"state", "failed"},
                                 {"message", message.isEmpty()
                                                 ? tr("The installer finished, but the app wasn't "
                                                      "found. Restart Skyrix and try again.")
                                                 : message}});
        emit changed();
        return;
    }
    m_setup.remove(service);
    emit changed();
    // Ready to use: an account to sign in to (nothing to do when there is one).
    if (m_store.accounts(service).isEmpty())
        addAccount(service);
    else
        for (const AgentAccount &a : m_store.accounts(service))
            refresh(a.id);
}

void AccountsController::setBusy(const QString &id, const QString &state)
{
    if (state.isEmpty())
        m_busy.remove(id);
    else
        m_busy.insert(id, state);
    emit changed();
}

QString AccountsController::addAccount(const QString &service)
{
    const auto s = spec(service);
    if (!s || !s->supported || executable(service).isEmpty())
        return {};
    if (s->sharedLogin && !m_store.accounts(service).isEmpty())
        return {}; // one sign-in for the whole system: one account
    AgentAccount a;
    a.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    a.service = service;
    a.configDir = QDir::cleanPath(m_dataDir + QStringLiteral("/accounts/") + service +
                                  QLatin1Char('/') + a.id);
    a.createdAt = QDateTime::currentDateTime();
    a.active = !m_store.active(service).has_value();
    QDir().mkpath(a.configDir);
    if (!m_store.add(a))
        return {};
    emit changed();
    if (s->loginOptional)
        refresh(a.id); // usable as it is; signing in stays a button on its row
    else
        signIn(a.id);
    return a.id;
}

void AccountsController::signIn(const QString &id)
{
    const auto a = m_store.account(id);
    const auto s = a ? spec(a->service) : std::nullopt;
    // Gemini signs in inside the CLI itself: it starts with no arguments.
    if (!a || !s || (s->loginArgs.isEmpty() && s->probe != AgentService::Probe::Gemini))
        return;
    if (!s->configSub.isEmpty())
        QDir().mkpath(a->configDir + QLatin1Char('/') + s->configSub);
    auto *p = new QProcess(this);
    p->setProcessEnvironment(environmentFor(*a));
    p->setWorkingDirectory(a->configDir);
#ifdef Q_OS_WIN
    if (m_newConsole) {
        // The official sign-in runs in its own console window the user can see and use.
        p->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
            args->flags |= CREATE_NEW_CONSOLE;
            args->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
        });
    }
#endif
    connect(p, &QProcess::finished, this, [this, p, id] {
        p->deleteLater();
        setBusy(id, {});
        refresh(id);
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, id](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        p->deleteLater();
        setBusy(id, {});
    });
    setBusy(id, QStringLiteral("signing-in"));
    p->start(executable(a->service), s->loginArgs);
}

void AccountsController::refresh(const QString &id)
{
    const auto a = m_store.account(id);
    const auto s = a ? spec(a->service) : std::nullopt;
    if (!a || !s)
        return;
    switch (s->probe) {
    case AgentService::Probe::Codex:
        return probeCodex(id, true);
    case AgentService::Probe::Gemini:
    case AgentService::Probe::OpenCode:
        return probeFiles(id, s->probe);
    case AgentService::Probe::Antigravity:
        if (m_infoEnabled)
            setBusy(id, QStringLiteral("checking"));
        return requestInfo(id, true); // its session says (signed in, plan)
    case AgentService::Probe::Claude:
        break;
    }
    if (s->statusArgs.isEmpty() || executable(a->service).isEmpty())
        return;
    auto *p = new QProcess(this);
    p->setProcessEnvironment(environmentFor(*a));
    connect(p, &QProcess::finished, this, [this, p, id] {
        p->deleteLater();
        auto acc = m_store.account(id);
        if (!acc) {
            setBusy(id, {});
            return;
        }
        const QJsonObject st = QJsonDocument::fromJson(p->readAllStandardOutput()).object();
        acc->signedIn = st.value("loggedIn").toBool();
        if (acc->signedIn) {
            acc->email = st.value("email").toString();
            QString plan = st.value("subscriptionType").toString();
            if (plan.isEmpty())
                plan = st.value("planTier").toString();
            acc->plan = plan;
        }
        acc->checkedAt = QDateTime::currentDateTime();
        m_store.update(*acc);
        setBusy(id, {});
        if (acc->signedIn)
            requestInfo(id, true);
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, id](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        p->deleteLater();
        setBusy(id, {});
    });
    setBusy(id, QStringLiteral("checking"));
    p->start(executable(a->service), s->statusArgs);
}

void AccountsController::refreshInfo()
{
    // One account after another: CLIs started all at once sometimes answer before they
    // know the plan (a short fallback list of models).
    if (m_paused) {
        m_missed = true;
        return;
    }
    int delay = 0;
    const QDateTime now = QDateTime::currentDateTime();
    for (const AgentAccount &a : m_store.accounts())
        if (a.signedIn) {
            const QString id = a.id;
            // Each check starts the account's CLI (hundreds of MB for a moment): the one in
            // use is asked often, the others and services that only list models seldom.
            // (Switching accounts by usage asks again by itself when it needs to know.)
            requestGoLimits(id);
            const bool limits =
                a.service == QLatin1String("claude") || a.service == QLatin1String("codex");
            const int freshSecs = a.service == QLatin1String("antigravity") ? 2 * 60
                                  : !limits                                 ? 3600
                                  : a.active                                ? 60
                                                                            : 15 * 60;
            if (const QDateTime last = m_infoAt.value(id);
                last.isValid() && last.secsTo(now) < freshSecs)
                continue;
            QTimer::singleShot(delay, this, [this, id] { requestInfo(id, false); });
            delay += kInfoStaggerMs;
        }
}

void AccountsController::setPaused(bool paused)
{
    m_paused = paused;
    if (!paused && std::exchange(m_missed, false))
        refreshInfo();
}

bool AccountsController::shrunk(const QString &before, const QJsonArray &after)
{
    // True when `after` lists only models `before` had, and fewer of them.
    QSet<QString> old;
    for (const auto &v : QJsonDocument::fromJson(before.toUtf8()).array())
        old.insert(v.toObject().value("value").toString());
    int kept = 0;
    for (const auto &v : after) {
        if (!old.contains(v.toObject().value("value").toString()))
            return false;
        ++kept;
    }
    return kept < old.size();
}

void AccountsController::requestInfo(const QString &id, bool force)
{
    const auto a = m_store.account(id);
    if (!m_infoEnabled || !a)
        return;
    const QDateTime now = QDateTime::currentDateTime();
    if (const QDateTime last = m_infoAt.value(id);
        !force && last.isValid() && last.secsTo(now) < 30)
        return;
    if (a->service == QLatin1String("codex")) { // plan limits from the app-server
        m_infoAt.insert(id, now);
        return probeCodex(id, false);
    }
    if (a->service == QLatin1String("gemini") || a->service == QLatin1String("opencode") ||
        a->service == QLatin1String("antigravity")) {
        // The models: from a session the agent opens over ACP (no prompt, nothing used).
        // Antigravity's session also says whether it is signed in, and its plan.
        const bool status = a->service == QLatin1String("antigravity");
        const QString exe = executable(a->service);
        if (exe.isEmpty() || (!a->signedIn && !status)) {
            setBusy(id, {});
            return;
        }
        m_infoAt.insert(id, now);
        acp::AgentSpec spec = a->service == QLatin1String("gemini") ? acp::AgentSpec::gemini()
                              : a->service == QLatin1String("opencode")
                                  ? acp::AgentSpec::opencode()
                                  : acp::AgentSpec::antigravity();
        QDir().mkpath(a->configDir);
        spec.args = spec.argsFor(a->configDir);
        auto *r = new acp::InfoRequest(spec, exe, environmentFor(*a), a->configDir, this);
        connect(
            r, &acp::InfoRequest::finished, this,
            [this, r, id, status](bool ok, const QJsonArray &models, const QString &) {
                QTimer::singleShot(3000, r, &QObject::deleteLater);
                auto acc = m_store.account(id);
                if (status) {
                    setBusy(id, {});
                    if (acc && (ok || r->authRequired())) {
                        const bool was = acc->signedIn;
                        const QString plan = acc->plan;
                        acc->signedIn = ok;
                        acc->plan = ok ? r->plan() : QString();
                        acc->checkedAt = QDateTime::currentDateTime();
                        if (!ok)
                            acc->models.clear();
                        m_store.update(*acc);
                        if (was != acc->signedIn || plan != acc->plan)
                            emit changed();
                        const acp::PlanLimits l = r->limits();
                        if (l.known())
                            reportUsage(id, l.fiveHour, l.weekly, l.fiveHourResets, l.weeklyResets);
                        acc = m_store.account(id);
                        // It keeps every session, and cannot delete one: the probe's own
                        // goes once the agent has exited.
                        static const QRegularExpression uuid(
                            QStringLiteral("^[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}$"));
                        if (acc && uuid.match(r->sessionId()).hasMatch()) {
                            const QString file = acc->configDir +
                                                 QStringLiteral("/.gemini/antigravity-cli/"
                                                                "conversations/") +
                                                 r->sessionId() + QStringLiteral(".db");
                            QTimer::singleShot(15000, this, [file] {
                                for (const char *end : {"", "-wal", "-shm"})
                                    QFile::remove(file + QLatin1String(end));
                            });
                        }
                    }
                }
                if (!ok || !acc || models.isEmpty())
                    return;
                const QString json =
                    QString::fromUtf8(QJsonDocument(models).toJson(QJsonDocument::Compact));
                if (json == acc->models)
                    return;
                acc->models = json;
                m_store.update(*acc);
                emit changed();
            });
        r->start();
        return;
    }
    if (a->service != QLatin1String("claude"))
        return; // no limits to ask for
    claudecli::AccountRef ref;
    ref.id = id;
    ref.executable = executable(a->service);
    ref.env = environmentFor(*a);
    if (ref.executable.isEmpty())
        return;
    m_infoAt.insert(id, now);
    auto *r = new claudecli::InfoRequest(ref, a->configDir, this);
    connect(r, &claudecli::InfoRequest::finished, this,
            [this, r, id](const claudecli::AccountInfo &info) {
                QTimer::singleShot(3000, r, &QObject::deleteLater); // let the CLI exit by itself
                auto acc = m_store.account(id);
                if (!info.ok || !acc)
                    return;
                const QString before = acc->plan;
                // The server's word on the plan; none means no paid plan (Free).
                if (info.usageAnswered)
                    acc->plan = info.plan.isEmpty() ? QStringLiteral("free") : info.plan;
                else if (!info.plan.isEmpty())
                    acc->plan = info.plan;
                if (!info.models.isEmpty()) {
                    // Fewer models on the same plan: maybe a CLI that answered before it knew
                    // the plan. Taken when the next answer says the same.
                    if (acc->plan == before && shrunk(acc->models, info.models) &&
                        m_shrunk.value(id) < 1) {
                        m_shrunk[id] = m_shrunk.value(id) + 1;
                        QTimer::singleShot(kRecheckMs, this, [this, id] { requestInfo(id, true); });
                    } else {
                        m_shrunk.remove(id);
                        acc->models = QString::fromUtf8(
                            QJsonDocument(info.models).toJson(QJsonDocument::Compact));
                    }
                }
                m_store.update(*acc);
                reportUsage(id, info.limits.fiveHour, info.limits.weekly,
                            info.limits.fiveHourResets, info.limits.weeklyResets);
            });
    r->start();
}

namespace {
QString goKeyName(const QString &id) { return QStringLiteral("opencode-go/") + id; }
} // namespace

void AccountsController::setLimitsSource(QNetworkAccessManager *nam, ISecretStore *secrets,
                                         const QString &goBaseUrl)
{
    m_nam = nam;
    m_secrets = secrets;
    m_goBaseUrl = goBaseUrl;
    if (m_secrets && m_secrets->available())
        for (const AgentAccount &a : m_store.accounts(QStringLiteral("opencode")))
            m_go[a.id].key = m_secrets->read(goKeyName(a.id)).has_value();
}

QString AccountsController::setLimitsKey(const QString &id, const QString &key)
{
    const auto a = m_store.account(id);
    if (!a || a->service != QLatin1String("opencode") || !m_secrets || !m_secrets->available())
        return tr("The system's key store is not available.");
    const QString trimmed = key.trimmed();
    if (trimmed.isEmpty()) {
        m_secrets->remove(goKeyName(id));
    } else {
        QString error;
        if (!m_secrets->write(goKeyName(id), trimmed, &error))
            return error.isEmpty() ? tr("The key could not be saved.") : error;
    }
    m_go[id] = {};
    m_go[id].key = !trimmed.isEmpty();
    // What the key before told is not this one's.
    AgentAccount fresh = *a;
    fresh.fiveHour = fresh.weekly = -1;
    fresh.fiveHourResets = fresh.weeklyResets = {};
    m_store.update(fresh);
    emit changed();
    requestGoLimits(id);
    return {};
}

void AccountsController::requestGoLimits(const QString &id)
{
    if (!m_go.value(id).key || !m_nam || !m_secrets || !m_infoEnabled)
        return;
    GoLimits &go = m_go[id];
    const QDateTime now = QDateTime::currentDateTime();
    if (go.askedAt.isValid() && go.askedAt.secsTo(now) < 60)
        return;
    const auto key = m_secrets->read(goKeyName(id));
    if (!key)
        return;
    go.askedAt = now;
    acp::fetchGoLimits(
        m_nam, *key, this,
        [this, id, now](const acp::PlanLimits &l, const QString &error) {
            const auto it = m_go.find(id);
            if (it == m_go.end() || it->askedAt != now)
                return; // another key since, or the account is gone
            it->error = error;
            if (!l.known()) {
                emit changed();
                return;
            }
            it->monthly = l.monthly;
            it->monthlyResets = l.monthlyResets;
            reportUsage(id, l.fiveHour, l.weekly, l.fiveHourResets, l.weeklyResets);
        },
        m_goBaseUrl);
}

void AccountsController::probeCodex(const QString &id, bool status)
{
    const auto a = m_store.account(id);
    const QString exe = a ? executable(a->service) : QString();
    if (!a || exe.isEmpty())
        return;
    if (status)
        setBusy(id, QStringLiteral("checking"));
    auto *r = new codexcli::CodexInfoRequest(exe, environmentFor(*a), this);
    connect(r, &codexcli::CodexInfoRequest::finished, this,
            [this, r, id, status](const codexcli::CodexAccountInfo &info) {
                QTimer::singleShot(3000, r, &QObject::deleteLater); // let the app-server exit
                if (status)
                    setBusy(id, {});
                auto acc = m_store.account(id);
                if (!acc || !info.ok)
                    return;
                const bool was = acc->signedIn;
                acc->signedIn = info.signedIn;
                if (info.signedIn) {
                    acc->email = info.email;
                    acc->plan = info.plan;
                    if (!info.models.isEmpty()) // the models the ChatGPT plan source offers
                        acc->models = QString::fromUtf8(
                            QJsonDocument(info.models).toJson(QJsonDocument::Compact));
                }
                acc->checkedAt = QDateTime::currentDateTime();
                m_store.update(*acc);
                if (info.signedIn && (info.fiveHour >= 0 || info.weekly >= 0))
                    reportUsage(id, info.fiveHour, info.weekly, info.fiveHourResets,
                                info.weeklyResets);
                else if (was != info.signedIn || status)
                    emit changed();
            });
    r->start();
}

void AccountsController::probeFiles(const QString &id, AgentService::Probe probe)
{
    auto acc = m_store.account(id);
    if (!acc)
        return;
    auto readJson = [](const QString &path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object()
                                           : QJsonObject();
    };
    if (probe == AgentService::Probe::Gemini) {
        // Signed in with Google: oauth_creds.json, and the address in google_accounts.json.
        const QString dir = acc->configDir + QStringLiteral("/.gemini");
        acc->signedIn = QFileInfo::exists(dir + QStringLiteral("/oauth_creds.json"));
        acc->email =
            acc->signedIn
                ? readJson(dir + QStringLiteral("/google_accounts.json")).value("active").toString()
                : QString();
        acc->plan.clear();
    } else {
        // The integrations OpenCode keeps (names only; the credentials are never read out).
        const QJsonObject auth =
            readJson(acc->configDir + QStringLiteral("/data/opencode/auth.json"));
        QStringList plans;
        for (auto it = auth.begin(); it != auth.end(); ++it) {
            const QString k = it.key();
            plans << (k == QLatin1String("opencode-go") ? QStringLiteral("go")
                      : k == QLatin1String("opencode")  ? QStringLiteral("zen")
                                                        : k);
        }
        // Without any, OpenCode still runs its free models (no account needed): usable, plan
        // "free".
        acc->signedIn = true;
        acc->plan = plans.isEmpty() ? QStringLiteral("free") : plans.join(QStringLiteral(", "));
    }
    acc->checkedAt = QDateTime::currentDateTime();
    m_store.update(*acc);
    emit changed();
    if (acc->signedIn)
        requestInfo(id, true); // the models it runs
}

void AccountsController::refreshAll()
{
    for (const AgentAccount &a : m_store.accounts())
        refresh(a.id);
}

void AccountsController::setActive(const QString &id)
{
    const auto a = m_store.account(id);
    if (!a || a->active)
        return;
    m_store.setActive(id);
    emit changed();
    emit activeChanged(a->service);
}

void AccountsController::rename(const QString &id, const QString &label)
{
    auto a = m_store.account(id);
    if (!a)
        return;
    a->label = label.trimmed();
    m_store.update(*a);
    emit changed();
}

void AccountsController::removeAccount(const QString &id)
{
    const auto a = m_store.account(id);
    if (!a)
        return;
    const auto s = spec(a->service);
    auto finish = [this, id, dir = a->configDir, service = a->service, wasActive = a->active] {
        m_store.remove(id);
        if (m_go.take(id).key && m_secrets)
            m_secrets->remove(goKeyName(id));
        // Only ever deletes a folder Skyrix created under its own data directory.
        if (dir.startsWith(QDir::cleanPath(m_dataDir + QStringLiteral("/accounts/"))))
            QDir(dir).removeRecursively();
        m_busy.remove(id);
        if (wasActive) {
            const QList<AgentAccount> rest = m_store.accounts(service);
            if (!rest.isEmpty())
                m_store.setActive(rest.first().id);
            emit activeChanged(service);
        }
        emit changed();
    };
    // A free OpenCode account has no sign-in to undo.
    const bool nothingToSignOut =
        !a->signedIn || (s && s->loginOptional && a->plan == QLatin1String("free"));
    if (!s || s->logoutArgs.isEmpty() || executable(a->service).isEmpty() || nothingToSignOut) {
        finish();
        return;
    }
    auto *p = new QProcess(this);
    p->setProcessEnvironment(environmentFor(*a));
    connect(p, &QProcess::finished, this, [p, finish] {
        p->deleteLater();
        finish();
    });
    connect(p, &QProcess::errorOccurred, this, [p, finish](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        p->deleteLater();
        finish();
    });
    setBusy(id, QStringLiteral("removing"));
    p->start(executable(a->service), s->logoutArgs);
    p->closeWriteChannel();
}

void AccountsController::seedDemo()
{
    const QDateTime now = QDateTime::currentDateTime();
    QJsonArray models;
    for (const char *m :
         {"opus|Opus 5.5", "sonnet|Sonnet 5.5", "fable|Fable 5.2", "haiku|Haiku 5.5",
          "claude-fable-5-1|Fable 5.1", "claude-haiku-4-5-20251001|Haiku 4.5",
          "claude-sonnet-5|Sonnet 5", "claude-opus-5|Opus 5", "claude-opus-4-8|Opus 4.8"}) {
        const QStringList p = QString::fromLatin1(m).split(QLatin1Char('|'));
        const bool effort = p[1] != QLatin1String("Haiku 4.5");
        models.append(QJsonObject{
            {"value", p[0]},
            {"displayName", p[1]},
            {"supportsEffort", effort},
            {"supportedEffortLevels",
             effort ? QJsonArray{"low", "medium", "high", "xhigh", "max"} : QJsonArray()}});
    }
    const QByteArray demoModels = QJsonDocument(models).toJson(QJsonDocument::Compact);
    auto add = [&](const char *id, const char *label, const char *email, const char *plan,
                   bool active, double five, double week, int order) {
        AgentAccount a;
        a.id = QString::fromLatin1(id);
        a.service = QStringLiteral("claude");
        a.label = QString::fromLatin1(label);
        a.email = QString::fromLatin1(email);
        a.plan = QString::fromLatin1(plan);
        a.configDir = QDir::cleanPath(m_dataDir + QStringLiteral("/accounts/claude/") + a.id);
        a.signedIn = true;
        a.active = active;
        a.createdAt = now.addSecs(order);
        a.fiveHour = five;
        a.weekly = week;
        a.fiveHourResets = now.addSecs(2 * 3600);
        a.weeklyResets = now.addDays(3);
        a.models = QString::fromUtf8(demoModels);
        m_store.add(a);
    };
    add("demo-work", "Work", "dev@company.example", "max", true, 0.34, 0.81, 0);
    add("demo-home", "Personal", "me@home.example", "pro", false, 0.05, 0.22, 1);
    add("demo-team", "", "team@company.example", "max", false, -1, -1, 2);
    add("demo-old", "", "old@home.example", "free", false, -1, -1, 3); // the plan ran out
    // A ChatGPT plan (Codex), its models as `model/list` reports them.
    {
        QJsonArray codexModels;
        // As `model/list` of Codex CLI 0.174 answers (hidden models left out).
        for (const char *m :
             {"gpt-6.2-sol|GPT-6.2-Sol", "gpt-6.2-astra|GPT-6.2-Astra",
              "gpt-6.1-terra|GPT-6.1 Terra", "gpt-6.1-sol|GPT-6.1-Sol", "gpt-6-astra|GPT-6-Astra",
              "gpt-6-sol|GPT-6-Sol", "gpt-6-luna|GPT-6-Luna", "gpt-5.6-sol|GPT-5.6-Sol",
              "gpt-5.6-terra|GPT-5.6-Terra", "gpt-5.6-luna|GPT-5.6-Luna", "gpt-5.5|GPT-5.5"})
            codexModels.append(
                QJsonObject{{"model", QString::fromLatin1(m).section(QLatin1Char('|'), 0, 0)},
                            {"displayName", QString::fromLatin1(m).section(QLatin1Char('|'), 1)},
                            {"hidden", false},
                            {"inputModalities", QJsonArray{"text", "image"}},
                            {"supportedReasoningEfforts",
                             QJsonArray{QJsonObject{{"reasoningEffort", "low"}},
                                        QJsonObject{{"reasoningEffort", "medium"}},
                                        QJsonObject{{"reasoningEffort", "high"}},
                                        QJsonObject{{"reasoningEffort", "xhigh"}}}}});
        AgentAccount c;
        c.id = QStringLiteral("demo-codex");
        c.service = QStringLiteral("codex");
        c.email = QStringLiteral("dev@company.example");
        c.plan = QStringLiteral("plus");
        c.configDir = QDir::cleanPath(m_dataDir + QStringLiteral("/accounts/codex/") + c.id);
        c.signedIn = true;
        c.active = true;
        c.createdAt = now.addSecs(4);
        c.fiveHour = 0.12;
        c.weekly = 0.4;
        c.fiveHourResets = now.addSecs(3 * 3600);
        c.weeklyResets = now.addDays(5);
        c.models = QString::fromUtf8(QJsonDocument(codexModels).toJson(QJsonDocument::Compact));
        m_store.add(c);
    }
    // OpenCode, its models as its ACP session lists them.
    {
        AgentAccount o;
        o.id = QStringLiteral("demo-opencode");
        o.service = QStringLiteral("opencode");
        o.plan = QStringLiteral("go");
        o.fiveHour = 0.18;
        o.weekly = 0.46;
        o.fiveHourResets = now.addSecs(3 * 3600);
        o.weeklyResets = now.addDays(4);
        m_go[o.id] = {true, 0.31, now.addDays(17), {}, {}};
        o.configDir = QDir::cleanPath(m_dataDir + QStringLiteral("/accounts/opencode/") + o.id);
        o.signedIn = true;
        o.active = true;
        o.createdAt = now.addSecs(5);
        o.models = QStringLiteral(
            "[{\"value\":\"opencode/big-pickle\",\"name\":\"opencode/Big Pickle\"},"
            "{\"value\":\"opencode/grok-code\",\"name\":\"opencode/Grok Code Fast\"},"
            "{\"value\":\"opencode/deepseek-v4.1-flash-free\",\"name\":\"opencode/DeepSeek V4.1 "
            "Flash Free\"},"
            "{\"value\":\"opencode-go/kimi-k3\",\"name\":\"opencode-go/Kimi K3\"}]");
        m_store.add(o);
        // …and one with no account: OpenCode's free models only.
        AgentAccount f;
        f.id = QStringLiteral("demo-opencode-free");
        f.service = o.service;
        f.plan = QStringLiteral("free");
        f.configDir = QDir::cleanPath(m_dataDir + QStringLiteral("/accounts/opencode/") + f.id);
        f.signedIn = true;
        f.createdAt = now.addSecs(6);
        f.models = QStringLiteral(
            "[{\"value\":\"opencode/big-pickle\",\"name\":\"opencode/Big Pickle\"},"
            "{\"value\":\"opencode/deepseek-v4.1-flash-free\",\"name\":\"opencode/DeepSeek V4.1 "
            "Flash Free\"}]");
        m_store.add(f);
    }
    // Antigravity on its free tier, its model and thinking levels as its ACP session lists them.
    {
        AgentAccount g;
        g.id = QStringLiteral("demo-antigravity");
        g.service = QStringLiteral("antigravity");
        g.email = QStringLiteral("dev@gmail.example");
        g.plan = QStringLiteral("free");
        g.configDir = QDir::cleanPath(m_dataDir + QStringLiteral("/accounts/antigravity/") + g.id);
        g.signedIn = true;
        g.active = true;
        g.createdAt = now.addSecs(7);
        g.weekly = 0.03; // the free tier has a weekly window only
        g.weeklyResets = now.addDays(1);
        g.models =
            QStringLiteral("[{\"value\":\"gemini-4-hydrogen\",\"name\":\"Gemini 4 Hydrogen\","
                           "\"efforts\":[\"low\",\"medium\",\"high\",\"xhigh\"]}]");
        m_store.add(g);
    }
    // Screenshots of installing a CLI: SKYRIX_DEMO_SETUP=1 shows Gemini not installed,
    // OpenCode installing and Codex after a failed install.
    if (qEnvironmentVariableIsSet("SKYRIX_DEMO_SETUP")) {
        for (const char *id : {"gemini", "opencode", "codex"})
            m_overrides.insert(QString::fromLatin1(id), QString());
        m_setup.insert(QStringLiteral("opencode"),
                       {{"state", "installing"}, {"message", tr("Installing Node.js…")}});
        m_setup.insert(
            QStringLiteral("codex"),
            {{"state", "failed"},
             {"message", QStringLiteral("npm error code EACCES\nnpm error "
                                        "permission denied, mkdir '/usr/lib/node_modules'")}});
    }
    emit changed();
}

std::optional<AgentAccount> AccountsController::activeAccount(const QString &service) const
{
    return m_store.active(service);
}

void AccountsController::reportUsage(const QString &accountId, double fiveHour, double weekly,
                                     const QDateTime &fiveHourResets, const QDateTime &weeklyResets)
{
    auto a = m_store.account(accountId);
    if (!a)
        return;
    // Warnings once per crossing: a window that has reset since counts from empty.
    const QDateTime now = QDateTime::currentDateTime();
    const auto used = [&now](double value, const QDateTime &resets) {
        return resets.isValid() && resets <= now ? 0.0 : value;
    };
    QList<std::pair<QString, std::pair<int, QDateTime>>> warnings;
    if (a->active) {
        if (const int level =
                crossedLevel(used(a->fiveHour, a->fiveHourResets), used(fiveHour, fiveHourResets)))
            warnings.append({QStringLiteral("fiveHour"), {level, fiveHourResets}});
        if (const int level =
                crossedLevel(used(a->weekly, a->weeklyResets), used(weekly, weeklyResets)))
            warnings.append({QStringLiteral("weekly"), {level, weeklyResets}});
    }
    if (fiveHour >= 0) {
        a->fiveHour = fiveHour;
        a->fiveHourResets = fiveHourResets;
    }
    if (weekly >= 0) {
        a->weekly = weekly;
        a->weeklyResets = weeklyResets;
    }
    m_store.update(*a);
    if (fiveHour >= 0 || weekly >= 0)
        m_usageAt.insert(a->id, now);
    emit changed();
    for (const auto &[window, w] : std::as_const(warnings))
        emit limitWarning(a->service, window, w.first,
                          w.second.isValid() ? w.second.toString(Qt::ISODate) : QString());
    checkAutoSwitch(a->service);
}

// --- Automatic switch by plan usage ----------------------------------------------------

namespace {

// How much of its plan an account has used: the fuller of its two windows (a window that
// has reset since counts as empty); < 0 when neither is known.
struct PlanUse {
    double peak = -1;
    QString window;   // "fiveHour" | "weekly" of the peak
    QDateTime resets; // when the window(s) over `threshold` empty again
};

PlanUse usageOf(const AgentAccount &a, double threshold, const QDateTime &now)
{
    const auto used = [&now](double value, const QDateTime &resets) {
        return value >= 0 && resets.isValid() && resets <= now ? 0.0 : value;
    };
    const double five = used(a.fiveHour, a.fiveHourResets);
    const double week = used(a.weekly, a.weeklyResets);
    PlanUse u;
    u.peak = std::max(five, week);
    u.window = week > five ? QStringLiteral("weekly") : QStringLiteral("fiveHour");
    // Under the threshold again once every full window has reset.
    if (five >= threshold && a.fiveHourResets.isValid())
        u.resets = a.fiveHourResets;
    if (week >= threshold && a.weeklyResets.isValid() &&
        (!u.resets.isValid() || a.weeklyResets > u.resets))
        u.resets = a.weeklyResets;
    return u;
}

} // namespace

bool AccountsController::reportsUsage(const QString &service)
{
    // Claude Code (control protocol) and Codex (app-server) report plan windows of every
    // account. (Antigravity does as well, but has only one; OpenCode only with a Go key.)
    return service == QLatin1String("claude") || service == QLatin1String("codex");
}

void AccountsController::loadAutoSwitch()
{
    const QJsonObject o =
        QJsonDocument::fromJson(SessionStore(m_store.connectionName())
                                    .setting(QStringLiteral("accounts.autoSwitch"))
                                    .toUtf8())
            .object();
    m_autoSwitch.clear();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonObject v = it.value().toObject();
        AutoSwitchSetting s;
        s.enabled = v.value("enabled").toBool();
        s.threshold = std::clamp(v.value("threshold").toInt(90), 50, 99);
        m_autoSwitch.insert(it.key(), s);
    }
}

void AccountsController::setAutoSwitch(const QString &service, bool enabled, int threshold)
{
    if (!spec(service))
        return;
    AutoSwitchSetting s{enabled, std::clamp(threshold, 50, 99)};
    m_autoSwitch.insert(service, s);
    QJsonObject o;
    for (auto it = m_autoSwitch.cbegin(); it != m_autoSwitch.cend(); ++it)
        o.insert(it.key(), QJsonObject{{"enabled", it->enabled}, {"threshold", it->threshold}});
    SessionStore(m_store.connectionName())
        .setSetting(QStringLiteral("accounts.autoSwitch"),
                    QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    m_exhaustedShown.remove(service); // a new threshold: tell again if nothing is left
    emit changed();
    checkAutoSwitch(service);
}

bool AccountsController::usageFresh(const QString &id) const
{
    if (!m_infoEnabled)
        return true; // nothing could ask again (sample accounts): what is stored is all there is
    const QDateTime at = m_usageAt.value(id);
    return at.isValid() && at.msecsTo(QDateTime::currentDateTime()) <= kUsageFreshMs;
}

QString AccountsController::displayName(const AgentAccount &a) const
{
    const QString name = !a.label.isEmpty() ? a.label : !a.email.isEmpty() ? a.email : a.id;
    return m_hideEmails ? maskEmailsIn(name) : name;
}

void AccountsController::checkAutoSwitch(const QString &service)
{
    const AutoSwitchSetting cfg = m_autoSwitch.value(service);
    if (!cfg.enabled || !reportsUsage(service))
        return;
    const auto active = m_store.active(service);
    if (!active || !active->signedIn)
        return;
    const QDateTime now = QDateTime::currentDateTime();
    const double threshold = cfg.threshold / 100.0;
    const PlanUse mine = usageOf(*active, threshold, now);
    if (mine.peak < threshold) {
        m_exhaustedShown.remove(service); // under it again: a later crossing is news
        return;
    }
    // The least used signed-in account, clearly under the threshold, by usage the CLI
    // reported recently. One not asked lately is asked first (the answer checks again).
    const double under = threshold - kSwitchMarginPercent / 100.0;
    std::optional<AgentAccount> best;
    double bestPeak = 2;
    QStringList stale;
    QDateTime firstFree = mine.resets;
    for (const AgentAccount &a : m_store.accounts(service)) {
        if (a.id == active->id || !a.signedIn)
            continue;
        const PlanUse u = usageOf(a, threshold, now);
        if (!usageFresh(a.id) || u.peak < 0) {
            stale << a.id;
            continue;
        }
        if (u.peak < under && u.peak < bestPeak) {
            best = a;
            bestPeak = u.peak;
        }
        if (u.resets.isValid() && (!firstFree.isValid() || u.resets < firstFree))
            firstFree = u.resets;
    }
    const QString serviceName = spec(service) ? spec(service)->name : service;
    if (best) {
        m_store.setActive(best->id);
        m_exhaustedShown.remove(service);
        m_lastSwitch.insert(service, QVariantMap{{"at", now.toString(Qt::ISODate)},
                                                 {"from", displayName(*active)},
                                                 {"to", displayName(*best)}});
        emit changed();
        emit activeChanged(service);
        emit autoSwitched(service, serviceName, displayName(*active), displayName(*best),
                          mine.window, qRound(mine.peak * 100));
        return;
    }
    // Accounts without recent usage: ask them once (a couple of minutes apart) before
    // saying that everything is used up.
    const QDateTime asked = m_staleAsked.value(service);
    if (!stale.isEmpty() && m_infoEnabled &&
        (!asked.isValid() || asked.msecsTo(now) > 2 * 60 * 1000)) {
        m_staleAsked.insert(service, now);
        int delay = 0;
        for (const QString &id : std::as_const(stale)) {
            QTimer::singleShot(delay, this, [this, id] { requestInfo(id, true); });
            delay += kInfoStaggerMs;
        }
        return;
    }
    if (m_exhaustedShown.contains(service))
        return;
    m_exhaustedShown.insert(service);
    emit changed();
    emit autoSwitchExhausted(service, serviceName, cfg.threshold,
                             firstFree.isValid() ? firstFree.toString(Qt::ISODate) : QString());
}

QString AccountsController::failOver(const QString &service, const QString &used)
{
    const AutoSwitchSetting cfg = m_autoSwitch.value(service);
    if (!reportsUsage(service))
        return {};
    auto active = m_store.active(service);
    if (!active)
        return {};
    const QDateTime now = QDateTime::currentDateTime();
    const double threshold = cfg.threshold / 100.0;
    // A turn runs to its end on the account it began with. When that one's limit runs out
    // after a switch, the account switched to is there for it (automatic switching or not).
    if (!used.isEmpty() && used != active->id) {
        if (auto spent = m_store.account(used);
            spent && usageOf(*spent, threshold, now).peak < 1.0) {
            if (spent->fiveHourResets.isValid() && spent->fiveHourResets <= now)
                spent->fiveHourResets = {};
            spent->fiveHour = 1.0;
            m_store.update(*spent);
            emit changed();
        }
        if (active->signedIn && usageOf(*active, threshold, now).peak < 0.99)
            return displayName(*active);
    }
    if (!cfg.enabled)
        return {};
    // The active account is used up, whatever it reported before (the CLI's own report
    // with the reset time follows when the turn ends).
    if (usageOf(*active, threshold, now).peak < 1.0) {
        if (active->fiveHourResets.isValid() && active->fiveHourResets <= now)
            active->fiveHourResets = {};
        active->fiveHour = 1.0;
        m_store.update(*active);
    }
    std::optional<AgentAccount> best;
    double bestScore = 2;
    for (const AgentAccount &a : m_store.accounts(service)) {
        if (a.id == active->id || !a.signedIn)
            continue;
        const double peak = usageOf(a, threshold, now).peak;
        if (peak >= 0.99)
            continue; // used up as well
        const double score = peak < 0 ? 0.5 : peak;
        if (score < bestScore) {
            best = a;
            bestScore = score;
        }
    }
    if (!best)
        return {};
    m_store.setActive(best->id);
    m_exhaustedShown.remove(service);
    const auto serviceSpec = spec(service);
    const QString serviceName = serviceSpec ? serviceSpec->name : service;
    m_lastSwitch.insert(service, QVariantMap{{"at", now.toString(Qt::ISODate)},
                                             {"from", displayName(*active)},
                                             {"to", displayName(*best)}});
    emit changed();
    emit activeChanged(service);
    emit autoSwitched(service, serviceName, displayName(*active), displayName(*best),
                      usageOf(*active, threshold, now).window, 100);
    // Its usage now, for the next decision.
    if (m_infoEnabled && !usageFresh(best->id))
        QTimer::singleShot(kInfoStaggerMs, this, [this, id = best->id] { requestInfo(id, true); });
    return displayName(*best);
}

QVariantMap AccountsController::autoSwitch() const
{
    QVariantMap out;
    const QDateTime now = QDateTime::currentDateTime();
    for (const AgentService &s : serviceSpecs()) {
        const AutoSwitchSetting cfg = m_autoSwitch.value(s.id);
        const double threshold = cfg.threshold / 100.0;
        const auto active = m_store.active(s.id);
        int signedIn = 0;
        std::optional<AgentAccount> next;
        double nextPeak = 2;
        for (const AgentAccount &a : m_store.accounts(s.id)) {
            if (!a.signedIn)
                continue;
            ++signedIn;
            if (active && a.id == active->id)
                continue;
            const double peak = usageOf(a, threshold, now).peak;
            if (peak >= 0 && peak < threshold - kSwitchMarginPercent / 100.0 && peak < nextPeak) {
                next = a;
                nextPeak = peak;
            }
        }
        QVariantMap m{{"enabled", cfg.enabled},
                      {"threshold", cfg.threshold},
                      {"supported", reportsUsage(s.id)},
                      {"accounts", signedIn},
                      {"exhausted", m_exhaustedShown.contains(s.id)}};
        if (next)
            m.insert("next", QVariantMap{{"label", displayName(*next)}, {"peak", nextPeak}});
        if (active && active->signedIn)
            m.insert("current", QVariantMap{{"label", displayName(*active)},
                                            {"peak", usageOf(*active, threshold, now).peak}});
        if (m_lastSwitch.contains(s.id))
            m.insert("last", m_lastSwitch.value(s.id));
        out.insert(s.id, m);
    }
    return out;
}

int AccountsController::crossedLevel(double before, double after)
{
    for (const int level : {95, 80}) {
        const double t = level / 100.0;
        if (after >= t && before < t)
            return level;
    }
    return 0;
}

} // namespace skyrix
