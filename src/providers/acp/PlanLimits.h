#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QObject>
#include <QString>

#include <functional>

class QNetworkAccessManager;

namespace skyrix::acp {

// How much of a plan's windows is used: 0..1, < 0 = the plan has no such window (or it is
// not known).
struct PlanLimits {
    double fiveHour = -1;
    double weekly = -1;
    double monthly = -1;
    QDateTime fiveHourResets;
    QDateTime weeklyResets;
    QDateTime monthlyResets;
    bool known() const { return fiveHour >= 0 || weekly >= 0 || monthly >= 0; }
};

// Antigravity's answer to its own `/usage` command (Markdown; no model is asked): what is
// left of each window per group of models. The Gemini models' group counts when there are
// several, else the fullest.
PlanLimits limitsFromUsageText(const QString &markdown);

// OpenCode Go's usage endpoint (documented for a Go API key): {rolling, weekly, monthly},
// each {percent, resetsAt}.
PlanLimits limitsFromGoUsage(const QByteArray &json);

// Asks OpenCode for the limits of the Go plan `key` belongs to. `error` is empty when the
// limits are known. The answer never comes after `context` is gone.
void fetchGoLimits(QNetworkAccessManager *nam, const QString &key, QObject *context,
                   std::function<void(const PlanLimits &, const QString &error)> done,
                   const QString &baseUrl = QStringLiteral("https://opencode.ai"));

} // namespace skyrix::acp
