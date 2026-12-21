#pragma once

#include <QByteArray>
#include <QDate>
#include <QJsonArray>
#include <QList>
#include <QString>

namespace skyrix {

// A Claude model as the public model catalog (models.dev) lists it once it is out.
struct ReleasedModel {
    QString id;      // API id, "claude-opus-5-6"
    QString name;    // as people name it, "Opus 5.6"
    QString family;  // fable | opus | sonnet | haiku
    int version = 0; // 5.6 -> 5006
    QDate released;
    qint64 contextWindow = 0;
    qint64 maxOutputTokens = 0;
};

namespace modelreleases {

// The public catalog Skyrix reads (no key, no account): every provider's models.
constexpr const char *kCatalogUrl = "https://models.dev/api.json";

// Anthropic's models from the catalog, newest first. Only plain family ids
// ("claude-opus-5-6", "claude-sonnet-5"): dated snapshots and aliases are left out.
QList<ReleasedModel> parseClaude(const QByteArray &catalogJson);

// Family and version of a plain Claude id; false for anything else.
bool parseId(const QString &id, QString *family, int *version);

// The released models a Claude Code CLI does not know yet, as entries of its own `initialize`
// model list: per family, the ones newer than the newest the CLI reports. A family the CLI
// does not list at all (the plan does not offer it) gets none. Effort settings come from the
// CLI's newest model of the family.
QJsonArray newerThanCli(const QJsonArray &reported, const QList<ReleasedModel> &released);

} // namespace modelreleases

} // namespace skyrix
