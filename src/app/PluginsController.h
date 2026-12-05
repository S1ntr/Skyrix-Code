#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include "core/Plugins.h"

namespace skyrix {

// QML `Plugins`: Settings → Plugins. Installs plugins from git (a preview first, a
// marketplace's plugins to pick from), switches them on and off, updates and removes them.
// QML never runs git or touches files itself.
class PluginsController : public QObject {
    Q_OBJECT
    // [{name, displayName, version, description, author, source, enabled, skills, commands,
    //   agents, hooks, mcpServers, warnings, error}]
    Q_PROPERTY(QVariantList plugins READ plugins NOTIFY changed)
    Q_PROPERTY(QString folder READ folder CONSTANT)
    // "" | "loading" | "ready" | "choose" | "error" | "installing"
    Q_PROPERTY(QString previewState READ previewState NOTIFY previewChanged)
    // A plugin's fields as above plus {update (one of that name is installed), choices:
    // [{name, description, unsupported}], error, link}
    Q_PROPERTY(QVariantMap preview READ preview NOTIFY previewChanged)
    // The plugin being updated, "" when none.
    Q_PROPERTY(QString updating READ updating NOTIFY changed)

public:
    explicit PluginsController(PluginInstaller *installer, QObject *parent = nullptr);

    QVariantList plugins() const { return m_plugins; }
    QString folder() const { return pluginsDir(); }
    QString previewState() const { return m_state; }
    QVariantMap preview() const { return m_preview; }
    QString updating() const { return m_updating; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void previewLink(const QString &link);
    Q_INVOKABLE void choose(const QString &name);
    Q_INVOKABLE void clearPreview();
    Q_INVOKABLE void install();
    Q_INVOKABLE void setEnabled(const QString &name, bool enabled);
    Q_INVOKABLE void update(const QString &name);
    Q_INVOKABLE void remove(const QString &name);
    Q_INVOKABLE void reveal(const QString &name) const;

    // Dev only (--demo-usage): one installed plugin with every kind of component.
    static void seedDemo(const QString &pluginsFolder);

signals:
    void changed();
    void previewChanged();
    // Something the agent uses changed (skills, commands, agents, hooks, MCP servers).
    void pluginsChanged();
    void failed(const QString &message);
    void installed(const QString &name);

private:
    void setPreview(const PluginInstaller::Preview &pv, const QString &link);

    PluginInstaller *m_installer;
    QVariantList m_plugins;
    QString m_state;
    QVariantMap m_preview;
    QString m_updating;
    int m_generation = 0;
};

} // namespace skyrix
