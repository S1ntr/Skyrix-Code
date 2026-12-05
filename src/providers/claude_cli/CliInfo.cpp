#include "providers/claude_cli/CliInfo.h"

#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>

namespace skyrix::claudecli {

namespace {

constexpr int kTimeoutMs = 30000;

int familyRank(const QString &name)
{
    static const QStringList order{QStringLiteral("fable"), QStringLiteral("opus"),
                                   QStringLiteral("sonnet"), QStringLiteral("haiku")};
    for (qsizetype i = 0; i < order.size(); ++i)
        if (name.startsWith(order[i], Qt::CaseInsensitive))
            return int(i);
    return int(order.size());
}

// "Opus 4.8" → 4008; no number → 0.
int versionOf(const QString &name)
{
    static const QRegularExpression number(QStringLiteral("(\\d+)(?:\\.(\\d+))?"));
    const auto m = number.match(name);
    return m.hasMatch() ? m.captured(1).toInt() * 1000 + m.captured(2).toInt() : 0;
}

} // namespace

InfoRequest::InfoRequest(const AccountRef &account, const QString &workingDir, QObject *parent)
    : QObject(parent), m_account(account)
{
    m_process.setProcessEnvironment(account.env);
    m_process.setWorkingDirectory(workingDir);
    m_process.setStandardErrorFile(QProcess::nullDevice());
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &InfoRequest::onReadyRead);
    connect(&m_process, &QProcess::finished, this, [this] {
        onReadyRead();
        done(m_models || m_usage);
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            done(false);
    });
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] { done(m_models || m_usage); });
}

InfoRequest::~InfoRequest()
{
    m_process.disconnect(this);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(2000);
    }
}

void InfoRequest::start()
{
    m_timeout.start(kTimeoutMs);
    m_process.start(m_account.executable,
                    {QStringLiteral("-p"), QStringLiteral("--input-format"),
                     QStringLiteral("stream-json"), QStringLiteral("--output-format"),
                     QStringLiteral("stream-json"), QStringLiteral("--verbose"),
                     QStringLiteral("--strict-mcp-config"),
                     QStringLiteral("--no-session-persistence")});
    for (const char *subtype : {"initialize", "get_usage"}) {
        const QJsonObject request{{"type", "control_request"},
                                  {"request_id", QLatin1String(subtype)},
                                  {"request", QJsonObject{{"subtype", QLatin1String(subtype)}}}};
        m_process.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    }
}

void InfoRequest::onReadyRead()
{
    m_buffer += m_process.readAllStandardOutput();
    for (qsizetype nl = m_buffer.indexOf('\n'); nl >= 0; nl = m_buffer.indexOf('\n')) {
        const QJsonObject o = QJsonDocument::fromJson(m_buffer.left(nl)).object();
        m_buffer.remove(0, nl + 1);
        if (o.value("type").toString() != QLatin1String("control_response"))
            continue;
        const QJsonObject r = o.value("response").toObject();
        const QJsonObject body = r.value("response").toObject();
        // An older CLI answers an unknown request with an error: keep what there is.
        if (r.value("request_id").toString() == QLatin1String("initialize")) {
            m_models = true;
            m_info.models = body.value("models").toArray();
        } else if (r.value("request_id").toString() == QLatin1String("get_usage")) {
            m_usage = true;
            m_info.usageAnswered = r.value("subtype").toString() == QLatin1String("success");
            m_info.plan = body.value("subscription_type").toString();
            m_info.limits = limitsFrom(body.value("rate_limits").toObject());
        }
    }
    if (m_models && m_usage)
        done(true);
}

void InfoRequest::done(bool ok)
{
    if (m_done)
        return;
    m_done = true;
    m_timeout.stop();
    m_process.closeWriteChannel(); // the CLI ends with its input
    m_info.ok = ok;
    m_info.limits.accountId = m_account.id;
    emit finished(m_info);
}

LimitReport InfoRequest::limitsFrom(const QJsonObject &rateLimits)
{
    LimitReport out;
    const auto read = [&rateLimits](const char *key, double &used, QDateTime &resets) {
        const QJsonObject w = rateLimits.value(QLatin1String(key)).toObject();
        if (!w.value("utilization").isDouble())
            return;
        used = std::clamp(w.value("utilization").toDouble() / 100.0, 0.0, 1.0);
        resets = QDateTime::fromString(w.value("resets_at").toString(), Qt::ISODateWithMs);
    };
    read("five_hour", out.fiveHour, out.fiveHourResets);
    read("seven_day", out.weekly, out.weeklyResets);
    return out;
}

QList<ModelInfo> InfoRequest::modelsFrom(const QJsonArray &reported, const QString &plan)
{
    QList<ModelInfo> out;
    for (const auto &v : reported) {
        const QJsonObject o = v.toObject();
        const QString value = o.value("value").toString();
        if (value.isEmpty() || value == QLatin1String("default"))
            continue;
        ModelInfo m;
        // The CLI's own name for it: an alias ("opus") keeps meaning the latest version.
        m.id = QStringLiteral("sub:claude:") + value;
        m.displayName = o.value("displayName").toString(value);
        m.supportsEffort = o.value("supportsEffort").toBool();
        for (const auto &l : o.value("supportedEffortLevels").toArray())
            m.effortLevels.append(l.toString());
        // Pro does not include Fable; the CLI lists it because credits can pay for it.
        if (plan == QLatin1String("pro") && familyRank(m.displayName) == 0)
            m.note = QObject::tr("Usage credits");
        out.append(m);
    }
    std::stable_sort(out.begin(), out.end(), [](const ModelInfo &a, const ModelInfo &b) {
        const int fa = familyRank(a.displayName), fb = familyRank(b.displayName);
        return fa != fb ? fa < fb : versionOf(a.displayName) > versionOf(b.displayName);
    });
    return out;
}

// --- ContextProbe ------------------------------------------------------------------

ContextProbe::ContextProbe(const AccountRef &account, const QString &workingDir, QStringList args,
                           QObject *parent)
    : QObject(parent), m_account(account), m_args(std::move(args))
{
    m_process.setProcessEnvironment(account.env);
    m_process.setWorkingDirectory(workingDir);
    m_process.setStandardErrorFile(QProcess::nullDevice());
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &ContextProbe::onReadyRead);
    connect(&m_process, &QProcess::finished, this, [this] {
        onReadyRead();
        done({});
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            done({});
    });
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] { done({}); });
}

ContextProbe::~ContextProbe()
{
    m_process.disconnect(this);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(2000);
    }
}

void ContextProbe::start()
{
    m_timeout.start(kTimeoutMs);
    m_process.start(m_account.executable, m_args);
    for (const char *subtype : {"initialize", "get_context_usage"}) {
        const QJsonObject request{{"type", "control_request"},
                                  {"request_id", QLatin1String(subtype)},
                                  {"request", QJsonObject{{"subtype", QLatin1String(subtype)}}}};
        m_process.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    }
}

void ContextProbe::onReadyRead()
{
    m_buffer += m_process.readAllStandardOutput();
    for (qsizetype nl = m_buffer.indexOf('\n'); nl >= 0 && !m_done; nl = m_buffer.indexOf('\n')) {
        const QJsonObject o = QJsonDocument::fromJson(m_buffer.left(nl)).object();
        m_buffer.remove(0, nl + 1);
        const QJsonObject r = o.value("response").toObject();
        if (o.value("type").toString() == QLatin1String("control_response") &&
            r.value("request_id").toString() == QLatin1String("get_context_usage"))
            done(r.value("subtype").toString() == QLatin1String("success")
                     ? detailFrom(r.value("response").toObject())
                     : QVariantMap());
    }
}

void ContextProbe::done(const QVariantMap &detail)
{
    if (m_done)
        return;
    m_done = true;
    m_timeout.stop();
    m_process.closeWriteChannel(); // the CLI ends with its input
    emit finished(detail);
}

QVariantMap ContextProbe::detailFrom(const QJsonObject &r)
{
    if (!r.value("categories").isArray())
        return {};
    const auto row = [](const QString &name, const QString &detail, qint64 tokens) {
        return QVariantMap{{"name", name}, {"detail", detail}, {"tokens", tokens}};
    };
    QVariantList categories;
    qint64 total = 0;
    bool messages = false;
    for (const auto &v : r.value("categories").toArray()) {
        const QJsonObject c = v.toObject();
        const QString id = c.value("id").toString();
        QString kind = c.value("kind").toString();
        if (c.value("isDeferred").toBool())
            kind = QStringLiteral("deferred");
        if (kind.isEmpty())
            kind = QStringLiteral("used");
        const qint64 tokens = c.value("tokens").toInteger();
        messages = messages || id == QLatin1String("messages");
        categories.append(QVariantMap{
            {"id", id}, {"name", c.value("name").toString()}, {"tokens", tokens}, {"kind", kind}});
    }
    // Messages: some CLI versions only report them in the breakdown.
    const QJsonObject mb = r.value("messageBreakdown").toObject();
    if (!messages) {
        qint64 sum = 0;
        for (const char *k :
             {"toolCallTokens", "toolResultTokens", "attachmentTokens", "assistantMessageTokens",
              "userMessageTokens", "redirectedContextTokens", "unattributedTokens"})
            sum += mb.value(QLatin1String(k)).toInteger();
        if (sum > 0) {
            categories.prepend(QVariantMap{{"id", "messages"},
                                           {"name", QObject::tr("Messages")},
                                           {"tokens", sum},
                                           {"kind", "used"}});
            // The free space shrinks by what was added.
            for (auto &v : categories) {
                QVariantMap c = v.toMap();
                if (c.value("kind").toString() == QLatin1String("free")) {
                    c["tokens"] = std::max<qint64>(0, c.value("tokens").toLongLong() - sum);
                    v = c;
                }
            }
        }
    }
    for (const auto &v : std::as_const(categories)) {
        const QVariantMap c = v.toMap();
        if (c.value("kind").toString() == QLatin1String("used"))
            total += c.value("tokens").toLongLong();
    }

    QVariantList memory, mcp, skills, agents;
    for (const auto &v : r.value("memoryFiles").toArray()) {
        const QJsonObject m = v.toObject();
        // The file name only, with its scope (Project, User…): no home paths.
        const QString path = m.value("path").toString();
        const QString name = path.mid(std::max(path.lastIndexOf('/'), path.lastIndexOf('\\')) + 1);
        memory.append(row(name, m.value("type").toString(), m.value("tokens").toInteger()));
    }
    for (const auto &v : r.value("mcpTools").toArray()) {
        const QJsonObject m = v.toObject();
        mcp.append(row(m.value("name").toString(), m.value("serverName").toString(),
                       m.value("tokens").toInteger()));
    }
    const QJsonObject sk = r.value("skills").toObject();
    for (const auto &v : sk.value("skillFrontmatter").toArray()) {
        const QJsonObject s = v.toObject();
        skills.append(row(s.value("name").toString(), s.value("source").toString(),
                          s.value("tokens").toInteger()));
    }
    for (const auto &v : r.value("agents").toArray()) {
        const QJsonObject a = v.toObject();
        agents.append(row(a.value("agentType").toString(), a.value("source").toString(),
                          a.value("tokens").toInteger()));
    }
    const auto byTokens = [](QVariantList &list) {
        std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value("tokens").toLongLong() > b.toMap().value("tokens").toLongLong();
        });
    };
    byTokens(mcp);
    byTokens(skills);
    byTokens(agents);

    return {
        {"total", total},
        {"window", r.value("maxTokens").toInteger()},
        {"compactAt", r.value("isAutoCompactEnabled").toBool(true)
                          ? r.value("autoCompactThreshold").toInteger()
                          : 0},
        {"model", r.value("model").toString()},
        {"by", QStringLiteral("Claude Code")},
        {"categories", categories},
        {"groups",
         QVariantMap{{"memory", memory}, {"mcp", mcp}, {"skills", skills}, {"agents", agents}}}};
}

} // namespace skyrix::claudecli
