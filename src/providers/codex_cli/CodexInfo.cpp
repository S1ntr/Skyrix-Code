#include "providers/codex_cli/CodexInfo.h"

#include <QJsonDocument>
#include <QTimeZone>

namespace skyrix::codexcli {

void readCodexAccount(const QJsonObject &result, CodexAccountInfo &info)
{
    const QJsonObject a = result.value("account").toObject();
    const QString type = a.value("type").toString();
    info.signedIn = !a.isEmpty();
    if (type == QLatin1String("chatgpt")) {
        info.email = a.value("email").toString();
        const QString plan = a.value("planType").toString();
        info.plan = plan == QLatin1String("unknown") ? QString() : plan;
    } else if (type == QLatin1String("apiKey")) {
        info.plan = QStringLiteral("api key");
    } else if (!type.isEmpty()) {
        info.plan = type; // amazonBedrock, gcp: managed elsewhere
    }
}

void readCodexLimits(const QJsonObject &result, CodexAccountInfo &info)
{
    const QJsonObject snap = result.value("rateLimits").toObject();
    for (const char *key : {"primary", "secondary"}) {
        const QJsonObject w = snap.value(QLatin1String(key)).toObject();
        if (w.isEmpty() || !w.contains("usedPercent"))
            continue;
        const double used = qBound(0.0, w.value("usedPercent").toDouble() / 100.0, 1.0);
        const qint64 resets = w.value("resetsAt").toInteger();
        const QDateTime at =
            resets > 0 ? QDateTime::fromSecsSinceEpoch(resets, QTimeZone::UTC).toLocalTime()
                       : QDateTime();
        // The windows are named by their length; the shorter one (300 min) is the 5-hour one.
        const qint64 mins = w.value("windowDurationMins").toInteger();
        const bool weekly =
            mins > 0 ? mins >= 24 * 60 : QLatin1String(key) == QLatin1String("secondary");
        if (weekly) {
            info.weekly = used;
            info.weeklyResets = at;
        } else {
            info.fiveHour = used;
            info.fiveHourResets = at;
        }
    }
    if (info.plan.isEmpty()) {
        const QString plan = snap.value("planType").toString();
        if (!plan.isEmpty() && plan != QLatin1String("unknown"))
            info.plan = plan;
    }
}

CodexInfoRequest::CodexInfoRequest(QString executable, QProcessEnvironment env, QObject *parent)
    : QObject(parent), m_executable(std::move(executable))
{
    m_process.setProcessEnvironment(env);
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(30000);
    connect(&m_timeout, &QTimer::timeout, this, &CodexInfoRequest::done);
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &CodexInfoRequest::onReadyRead);
    connect(&m_process, &QProcess::finished, this, &CodexInfoRequest::done);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            done();
    });
}

CodexInfoRequest::~CodexInfoRequest()
{
    m_process.disconnect(this);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(2000);
    }
}

void CodexInfoRequest::start()
{
    m_timeout.start();
    m_process.start(m_executable, {QStringLiteral("app-server")});
    send({{"id", 1},
          {"method", "initialize"},
          {"params",
           QJsonObject{{"clientInfo", QJsonObject{{"name", "skyrix-code"}, {"version", "1"}}}}}});
    send({{"method", "initialized"}});
    send({{"id", 2}, {"method", "account/read"}, {"params", QJsonObject{}}});
}

void CodexInfoRequest::send(const QJsonObject &message)
{
    QJsonObject m = message;
    m.insert("jsonrpc", "2.0");
    m_process.write(QJsonDocument(m).toJson(QJsonDocument::Compact) + '\n');
}

void CodexInfoRequest::onReadyRead()
{
    m_buffer += m_process.readAllStandardOutput();
    qsizetype nl;
    while ((nl = m_buffer.indexOf('\n')) >= 0) {
        const QJsonObject m = QJsonDocument::fromJson(m_buffer.left(nl)).object();
        m_buffer.remove(0, nl + 1);
        const int id = m.value("id").toInt(-1);
        if (id == 2) {
            m_info.ok = true;
            m_account = true;
            readCodexAccount(m.value("result").toObject(), m_info);
            if (!m_info.signedIn)
                return done();
            send({{"id", 3}, {"method", "account/rateLimits/read"}});
        } else if (id == 3) {
            m_limits = true;
            if (m.contains("result"))
                readCodexLimits(m.value("result").toObject(), m_info); // an API key has none
            askModels();
        } else if (id >= 4) {
            // The models this account can run, page by page (nothing is sent to a model).
            const QJsonObject r = m.value("result").toObject();
            for (const auto &v : r.value("data").toArray())
                m_info.models.append(v);
            const QString next = r.value("nextCursor").toString();
            if (next.isEmpty() || id >= 12)
                return done();
            send({{"id", id + 1},
                  {"method", "model/list"},
                  {"params", QJsonObject{{"cursor", next}}}});
        }
    }
}

void CodexInfoRequest::askModels()
{
    send({{"id", 4}, {"method", "model/list"}, {"params", QJsonObject{}}});
}

void CodexInfoRequest::done()
{
    if (m_done)
        return;
    m_done = true;
    m_timeout.stop();
    m_process.closeWriteChannel(); // the app-server ends at end of input
    emit finished(m_info);
}

} // namespace skyrix::codexcli
