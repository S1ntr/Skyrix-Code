#pragma once

#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantMap>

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

    // The side panel as a session left it: {panels: PanelLayout::save(), open: shown or
    // not}; an empty map for a session that never had one (nothing open). Kept for the
    // `kMaxSessionLayouts` sessions used last.
    Q_INVOKABLE QVariantMap sessionLayout(const QString &session) const;
    Q_INVOKABLE void setSessionLayout(const QString &session, const QString &panels, bool open);
    // A draft became a session: its side panel goes with it.
    Q_INVOKABLE void moveSessionLayout(const QString &from, const QString &to);
    Q_INVOKABLE void forgetSessionLayout(const QString &session);
    static constexpr int kMaxSessionLayouts = 300;

    Q_INVOKABLE void sync();

    static QString normalizeRoot(const QString &root);
    static QString groupFor(const QString &normalizedRoot);

signals:
    void projectRootChanged();

private:
    QString scopedKey(const QString &key) const;
    static QString sessionKey(const QString &session);

    std::unique_ptr<QSettings> m_settings;
    QString m_projectRoot;
    qint64 m_lastUsed = 0;
};

} // namespace skyrix
