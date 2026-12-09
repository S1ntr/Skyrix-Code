#include "core/LayoutStateStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QUrl>

#include <algorithm>

namespace skyrix {

LayoutStateStore::LayoutStateStore(const QString &settingsFile, QObject *parent)
    : QObject(parent), m_settings(std::make_unique<QSettings>(settingsFile, QSettings::IniFormat))
{
}

LayoutStateStore::~LayoutStateStore() = default;

void LayoutStateStore::setProjectRoot(const QString &root)
{
    const QString normalized = normalizeRoot(root);
    if (normalized == m_projectRoot)
        return;
    m_projectRoot = normalized;
    emit projectRootChanged();
}

QString LayoutStateStore::normalizeRoot(const QString &root)
{
    if (root.trimmed().isEmpty())
        return {};
    QString path = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
#ifdef Q_OS_WIN
    path = path.toLower();
#endif
    return path;
}

QString LayoutStateStore::groupFor(const QString &normalizedRoot)
{
    if (normalizedRoot.isEmpty())
        return QStringLiteral("project-default");
    const QByteArray hash =
        QCryptographicHash::hash(normalizedRoot.toUtf8(), QCryptographicHash::Sha1).toHex();
    return QStringLiteral("project-") + QString::fromLatin1(hash.left(16));
}

QString LayoutStateStore::scopedKey(const QString &key) const
{
    return groupFor(m_projectRoot) + QLatin1Char('/') + key;
}

QVariant LayoutStateStore::value(const QString &key, const QVariant &defaultValue) const
{
    return m_settings->value(scopedKey(key), defaultValue);
}

void LayoutStateStore::setValue(const QString &key, const QVariant &value)
{
    m_settings->setValue(scopedKey(key), value);
    if (!m_projectRoot.isEmpty())
        m_settings->setValue(groupFor(m_projectRoot) + QStringLiteral("/_root"), m_projectRoot);
}

bool LayoutStateStore::boolValue(const QString &key, bool defaultValue) const
{
    return m_settings->value(scopedKey(key), defaultValue).toBool();
}

QVariant LayoutStateStore::globalValue(const QString &key, const QVariant &defaultValue) const
{
    return m_settings->value(QStringLiteral("global/") + key, defaultValue);
}

void LayoutStateStore::setGlobalValue(const QString &key, const QVariant &value)
{
    m_settings->setValue(QStringLiteral("global/") + key, value);
}

QString LayoutStateStore::sessionKey(const QString &session)
{
    // Ids are uuids, a draft is "draft:<project>": nothing QSettings would read as a group.
    return QStringLiteral("sessionLayouts/") +
           QString::fromLatin1(QUrl::toPercentEncoding(session));
}

QVariantMap LayoutStateStore::sessionLayout(const QString &session) const
{
    if (session.isEmpty())
        return {};
    const QString key = sessionKey(session);
    if (!m_settings->contains(key + QStringLiteral("/panels")))
        return {};
    return {
        {QStringLiteral("panels"), m_settings->value(key + QStringLiteral("/panels")).toString()},
        {QStringLiteral("open"), m_settings->value(key + QStringLiteral("/open")).toBool()}};
}

void LayoutStateStore::setSessionLayout(const QString &session, const QString &panels, bool open)
{
    if (session.isEmpty())
        return;
    const QString key = sessionKey(session);
    m_settings->setValue(key + QStringLiteral("/panels"), panels);
    m_settings->setValue(key + QStringLiteral("/open"), open);
    // Strictly rising, so the order holds within one millisecond too.
    m_lastUsed = std::max(QDateTime::currentMSecsSinceEpoch(), m_lastUsed + 1);
    m_settings->setValue(key + QStringLiteral("/used"), m_lastUsed);
    // Only the sessions used last: the oldest go.
    m_settings->beginGroup(QStringLiteral("sessionLayouts"));
    QStringList ids = m_settings->childGroups();
    if (ids.size() > kMaxSessionLayouts) {
        std::sort(ids.begin(), ids.end(), [this](const QString &a, const QString &b) {
            return m_settings->value(a + QStringLiteral("/used")).toLongLong() >
                   m_settings->value(b + QStringLiteral("/used")).toLongLong();
        });
        for (qsizetype i = kMaxSessionLayouts; i < ids.size(); ++i)
            m_settings->remove(ids.at(i));
    }
    m_settings->endGroup();
}

void LayoutStateStore::moveSessionLayout(const QString &from, const QString &to)
{
    const QVariantMap l = sessionLayout(from);
    if (l.isEmpty() || to.isEmpty() || from == to)
        return;
    setSessionLayout(to, l.value(QStringLiteral("panels")).toString(),
                     l.value(QStringLiteral("open")).toBool());
    forgetSessionLayout(from);
}

void LayoutStateStore::forgetSessionLayout(const QString &session)
{
    if (!session.isEmpty())
        m_settings->remove(sessionKey(session));
}

void LayoutStateStore::sync() { m_settings->sync(); }

} // namespace skyrix
