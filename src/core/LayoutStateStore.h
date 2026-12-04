#pragma once

#include <QObject>
#include <QString>
#include <QVariant>

#include <memory>

class QSettings;

namespace skyrix {

// Persists UI layout state (panel sizes, visibility, active tabs, theme) per project.
// Keyed by the normalized project root; "default" is used until a project is opened.
class LayoutStateStore : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString projectRoot READ projectRoot WRITE setProjectRoot NOTIFY projectRootChanged)

public:
    // settingsFile: INI file path. Tests pass a temp path so the real profile is never touched.
    explicit LayoutStateStore(const QString &settingsFile, QObject *parent = nullptr);
    ~LayoutStateStore() override;

    QString projectRoot() const { return m_projectRoot; }
    void setProjectRoot(const QString &root);

    // Per-project values.
    Q_INVOKABLE QVariant value(const QString &key, const QVariant &defaultValue = {}) const;
    Q_INVOKABLE void setValue(const QString &key, const QVariant &value);
    // INI stores bools as strings ("false" is truthy in JS) — use this for flags.
    Q_INVOKABLE bool boolValue(const QString &key, bool defaultValue) const;

    // App-wide values (theme, accent) shared across projects.
    Q_INVOKABLE QVariant globalValue(const QString &key, const QVariant &defaultValue = {}) const;
    Q_INVOKABLE void setGlobalValue(const QString &key, const QVariant &value);

    Q_INVOKABLE void sync();

    static QString normalizeRoot(const QString &root);
    static QString groupFor(const QString &normalizedRoot);

signals:
    void projectRootChanged();

private:
    QString scopedKey(const QString &key) const;

    std::unique_ptr<QSettings> m_settings;
    QString m_projectRoot;
};

} // namespace skyrix
