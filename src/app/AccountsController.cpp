#include "app/AccountsController.h"

#include <QSet>

#include <QElapsedTimer>

#include "core/SessionStore.h"
#include "providers/claude_cli/CliInfo.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QUuid>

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
              QStringLiteral("anthropic"),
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
    // Not verified yet: listed so the user sees what is coming and whether it is installed.
    s.append({QStringLiteral("codex"),
              QStringLiteral("ChatGPT (Codex)"),
              QString(),
              QStringLiteral("codex"),
              QStringLiteral("CODEX_HOME"),
              {},
              {},
              {},
              false});
    s.append({QStringLiteral("gemini"),
              QStringLiteral("Gemini / Antigravity"),
              QStringLiteral("googlegemini"),
              QStringLiteral("gemini"),
              QString(),
              {},
              {},
              {},
              false});
    s.append({QStringLiteral("opencode"),
              QStringLiteral("OpenCode (Go / Zen)"),
              QString(),
              QStringLiteral("opencode"),
              QString(),
              {},
              {},
              {},
              false});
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
    const QString path = s ? QStandardPaths::findExecutable(s->binary) : QString();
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
            env.insert(s->configEnv, QDir::toNativeSeparators(a.configDir));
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

QVariantMap AccountsController::activeAccounts() const
{
    QVariantMap out;
    for (const AgentService &s : serviceSpecs())
        if (const auto a = m_store.active(s.id))
            out.insert(s.id, accountMap(*a, m_hideEmails));
    return out;
}

QVariantList AccountsController::services() const
{
    QVariantList out;
    for (const AgentService &s : serviceSpecs()) {
        QVariantList accounts;
        for (const AgentAccount &a : m_store.accounts(s.id)) {
            QVariantMap m = accountMap(a, m_hideEmails);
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
            {"accounts", accounts}});
    }
    return out;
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
    signIn(a.id);
    return a.id;
}

void AccountsController::signIn(const QString &id)
{
    const auto a = m_store.account(id);
    const auto s = a ? spec(a->service) : std::nullopt;
    if (!a || !s || s->loginArgs.isEmpty())
        return;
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
    if (!a || !s || s->statusArgs.isEmpty() || executable(a->service).isEmpty())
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
    int delay = 0;
    for (const AgentAccount &a : m_store.accounts())
        if (a.signedIn) {
            const QString id = a.id;
            QTimer::singleShot(delay, this, [this, id] { requestInfo(id, false); });
            delay += kInfoStaggerMs;
        }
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
    if (!m_infoEnabled || !a || a->service != QLatin1String("claude"))
        return;
    const QDateTime now = QDateTime::currentDateTime();
    if (const QDateTime last = m_infoAt.value(id);
        !force && last.isValid() && last.secsTo(now) < 30)
        return;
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
    if (!s || s->logoutArgs.isEmpty() || executable(a->service).isEmpty() || !a->signedIn) {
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
    emit changed();
    for (const auto &[window, w] : std::as_const(warnings))
        emit limitWarning(a->service, window, w.first,
                          w.second.isValid() ? w.second.toString(Qt::ISODate) : QString());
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
