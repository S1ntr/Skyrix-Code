#include "core/LayoutStateStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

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

void LayoutStateStore::sync()
{
    m_settings->sync();
}

} // namespace skyrix
