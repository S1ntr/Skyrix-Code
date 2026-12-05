// SessionManager: the user's permission rules (Settings → Permissions), kept as an app
// setting and applied by PermissionService; Claude Code gets the ones it can express.

#include "app/SessionManager.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace skyrix {

QVariantList SessionManager::permissionRules() const
{
    return PermissionService::rulesToJson(m_permissions.rules()).toVariantList();
}

void SessionManager::setPermissionRules(const QVariantList &rules)
{
    const QList<PermissionService::Rule> parsed =
        PermissionService::rulesFromJson(QJsonArray::fromVariantList(rules));
    if (parsed == m_permissions.rules())
        return;
    m_permissions.setRules(parsed);
    m_store.setSetting(
        QStringLiteral("permissions.rules"),
        QString::fromUtf8(
            QJsonDocument(PermissionService::rulesToJson(parsed)).toJson(QJsonDocument::Compact)));
    emit permissionRulesChanged();
}

QStringList SessionManager::cliRules(const QList<PermissionService::Rule> &rules,
                                     const QString &action)
{
    QStringList out;
    for (const PermissionService::Rule &r : rules) {
        if (r.action != action)
            continue;
        const QString tool = r.tool.toLower();
        const QString pattern = r.pattern == QLatin1String("*") ? QString() : r.pattern;
        const bool wild = pattern.contains(u'*') || pattern.contains(u'?');
        if (tool == QLatin1String("shell")) {
            // Claude Code matches commands exactly or by prefix ("npm test:*").
            const QString head = pattern.left(pattern.size() - 1);
            if (pattern.isEmpty())
                out << QStringLiteral("Bash");
            else if (!wild)
                out << QStringLiteral("Bash(%1)").arg(pattern);
            else if (pattern.endsWith(u'*') && !head.contains(u'*') && !head.contains(u'?'))
                out << QStringLiteral("Bash(%1:*)").arg(head.trimmed());
        } else if (tool == QLatin1String("edit") || tool == QLatin1String("read")) {
            // Paths: its globs, where "**" spans folders like Skyrix's "*".
            QString path = pattern;
            path.replace(QStringLiteral("*"), QStringLiteral("**"));
            const QStringList names =
                tool == QLatin1String("edit")
                    ? QStringList{QStringLiteral("Edit"), QStringLiteral("Write")}
                    : QStringList{QStringLiteral("Read")};
            for (const QString &n : names)
                out << (pattern.isEmpty() ? n : QStringLiteral("%1(%2)").arg(n, path));
        } else if (tool == QLatin1String("web") && !wild) {
            out << (pattern.isEmpty() ? QStringLiteral("WebFetch")
                                      : QStringLiteral("WebFetch(domain:%1)").arg(pattern));
        }
    }
    return out;
}

} // namespace skyrix
