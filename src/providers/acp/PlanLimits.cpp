#include "providers/acp/PlanLimits.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimeZone>

#include <algorithm>

#include "core/AppInfo.h"

namespace skyrix::acp {

namespace {

void takeFuller(double &value, QDateTime &resets, double used, const QDateTime &at)
{
    if (used <= value)
        return;
    value = used;
    resets = at;
}

} // namespace

PlanLimits limitsFromUsageText(const QString &markdown)
{
    static const QRegularExpression group(QStringLiteral(R"(^\s*[-*]\s+\*\*(.+?)\*\*)"));
    static const QRegularExpression window(
        QStringLiteral(
            R"((weekly|(?:5|five)[\s-]*h(?:ou)?rs?)\b[^:]*:\s*([\d.]+)\s*%(?:\s*\(resets\s+(\d{4}-\d\d-\d\d \d\d:\d\d)(?:\s+(\w+))?)?)"),
        QRegularExpression::CaseInsensitiveOption);
    PlanLimits all, gemini;
    bool inGemini = false;
    for (const QString &line : markdown.split(QLatin1Char('\n'))) {
        if (const auto g = group.match(line); g.hasMatch())
            inGemini = g.captured(1).contains(QLatin1String("gemini"), Qt::CaseInsensitive);
        const auto m = window.match(line);
        if (!m.hasMatch() || !line.contains(QLatin1String("remaining"), Qt::CaseInsensitive))
            continue;
        const double used = std::clamp(1.0 - m.captured(2).toDouble() / 100.0, 0.0, 1.0);
        // Written in the computer's own time zone ("CET").
        QDateTime at = QDateTime::fromString(m.captured(3), QStringLiteral("yyyy-MM-dd HH:mm"));
        if (at.isValid() &&
            (m.captured(4) == QLatin1String("UTC") || m.captured(4) == QLatin1String("GMT")))
            at = QDateTime(at.date(), at.time(), QTimeZone::UTC).toLocalTime();
        const bool weekly = m.captured(1).startsWith(QLatin1Char('w'), Qt::CaseInsensitive);
        for (PlanLimits *l : {&all, &gemini}) {
            if (l == &gemini && !inGemini)
                continue;
            if (weekly)
                takeFuller(l->weekly, l->weeklyResets, used, at);
            else
                takeFuller(l->fiveHour, l->fiveHourResets, used, at);
        }
    }
    return gemini.known() ? gemini : all;
}

PlanLimits limitsFromGoUsage(const QByteArray &json)
{
    PlanLimits out;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const auto read = [&o](const char *key, double &value, QDateTime &resets) {
        const QJsonObject w = o.value(QLatin1String(key)).toObject();
        if (w.value("status").toString() == QLatin1String("rate-limited"))
            value = 1.0;
        else if (w.value("percent").isDouble())
            value = std::clamp(w.value("percent").toDouble() / 100.0, 0.0, 1.0);
        else
            return;
        resets = QDateTime::fromString(w.value("resetsAt").toString(), Qt::ISODate).toLocalTime();
    };
    read("rolling", out.fiveHour, out.fiveHourResets);
    read("weekly", out.weekly, out.weeklyResets);
    read("monthly", out.monthly, out.monthlyResets);
    return out;
}

void fetchGoLimits(QNetworkAccessManager *nam, const QString &key, QObject *context,
                   std::function<void(const PlanLimits &, const QString &)> done,
                   const QString &baseUrl)
{
    QNetworkRequest req(QUrl(baseUrl + QStringLiteral("/inference/go/v1/usage")));
    req.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    req.setRawHeader("User-Agent", "skyrix-code/" + AppInfo::version().toUtf8());
    // The key goes nowhere else.
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(15000);
    QNetworkReply *reply = nam->get(req);
    QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    QObject::connect(reply, &QNetworkReply::finished, context, [reply, done = std::move(done)] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            return done({}, QObject::tr("OpenCode does not accept this key."));
        if (status == 403)
            return done({}, QObject::tr("This key's account has no Go plan."));
        const PlanLimits l = status == 200 ? limitsFromGoUsage(reply->readAll()) : PlanLimits();
        done(l, l.known()    ? QString()
                : status > 0 ? QObject::tr("OpenCode answered without the limits (%1).").arg(status)
                             : reply->errorString());
    });
}

} // namespace skyrix::acp
