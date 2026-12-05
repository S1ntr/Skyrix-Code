#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <functional>
#include <memory>

class QProcess;

namespace skyrix {

// Plugins in Claude Code's format: a folder with `.claude-plugin/plugin.json` (optional) and
// the default component folders `skills/`, `commands/`, `agents/`, `hooks/hooks.json` and
// `.mcp.json`, or the paths the manifest gives instead. Installed plugins live in
// ~/.skyrix-code/plugins/<name>; every component of an enabled plugin joins the user's own.
// `${CLAUDE_PLUGIN_ROOT}`, `${CLAUDE_PLUGIN_DATA}` and `${CLAUDE_PROJECT_DIR}` are expanded
// where Claude Code expands them.
struct PluginCommand {
    QString name; // "<plugin>:<command>"
    QString path; // the Markdown file, empty for inline content
    QString content;
    QString description, argumentHint;
};

struct Plugin {
    QString name, displayName, version, description, author;
    QString dir;    // installed folder
    QString source; // where it was installed from (shown, and used to update)
    bool enabled = true;
    QStringList skillRoots; // folders holding skill folders (or one skill)
    QList<PluginCommand> commands;
    QStringList agentFiles;
    QJsonObject hooks;       // event map, merged from every hooks file / inline object
    QJsonObject mcpServers;  // name → server entry (variables not expanded yet)
    QStringList warnings;    // components that did not load
    QString error;           // not a plugin at all
    QString dataDir() const; // ${CLAUDE_PLUGIN_DATA}
};

// Reads one plugin folder. `fallbackName` names a plugin without a manifest.
Plugin readPlugin(const QString &dir, const QString &fallbackName = {});
// Replaces the plugin variables in `text` (paths in the system's form).
QString expandPluginVars(QString text, const Plugin &plugin, const QString &projectRoot = {});
// Skill folders below the plugin's skill roots (a root that is a skill itself counts).
QStringList pluginSkillDirs(const Plugin &plugin);
// Names of the plugin's skills, commands, agents, hook events and MCP servers, for the UI.
QVariantMap pluginSummary(const Plugin &plugin);

// The installed plugins (process-wide, like the user's providers). Reads the folder once and
// again after changes; `setPluginsDir` points it at ~/.skyrix-code/plugins (dev runs: their
// own). Enabled state is kept in `<pluginsDir>/../plugins.json` ({"disabled": [names]}).
void setPluginsDir(const QString &dir);
QString pluginsDir();
QList<Plugin> installedPlugins();
QList<Plugin> enabledPlugins();
void setPluginEnabled(const QString &name, bool enabled);
void reloadPlugins();

// A marketplace (`.claude-plugin/marketplace.json`) entry.
struct MarketplaceEntry {
    QString name, description;
    QString path;        // relative source: folder inside the marketplace's repository
    QString gitUrl;      // remote source: repository to clone…
    QString gitPath;     // …and the folder inside it ("" = its root)
    QString ref;         // branch or tag, "" = default
    QString unsupported; // a source type Skyrix cannot fetch (npm, archive)
};
QList<MarketplaceEntry> parseMarketplace(const QJsonObject &json);
// "owner/repo", a GitHub link or any git URL → what `git clone` takes.
QString gitCloneUrl(const QString &text);

// Installs plugins from git: clones (shallow) into a temporary folder, offers the plugins of a
// marketplace, then moves the chosen plugin into place. Runs `git` as a child process; nothing
// blocks the UI thread. Without git it says so.
class PluginInstaller : public QObject {
    Q_OBJECT
public:
    struct Preview {
        Plugin plugin;                   // ready to install (its folder is the temporary one)
        QList<MarketplaceEntry> choices; // a marketplace: pick one
        QString url;                     // what the user pasted
        QString error;
        bool ok() const { return error.isEmpty() && choices.isEmpty() && plugin.error.isEmpty(); }
    };
    using Done = std::function<void(const Preview &)>;

    explicit PluginInstaller(QString git = QStringLiteral("git"), QObject *parent = nullptr);
    ~PluginInstaller() override;

    // Clones `link` and reads what is there.
    void preview(const QString &link, Done done);
    // A marketplace's plugin, from the last preview.
    void choose(const QString &name, Done done);
    // Moves the previewed plugin into the plugins folder (replacing one of the same name).
    // Returns the installed name, or empty with `error`.
    QString install(QString *error);
    // Installs the plugin again from where it came from.
    void update(const QString &name, std::function<void(const QString &error)> done);
    static bool remove(const QString &name, QString *error);
    // Drops the temporary clone.
    void discard();
    bool busy() const { return m_busy; }

private:
    void clone(const QString &url, const QString &ref,
               std::function<void(const QString &dir, const QString &error)> done);
    Preview read(const QString &dir, const QString &url, const QString &subPath);

    QString m_git;
    bool m_busy = false;
    QString m_tmp; // the clone of the last preview
    QString m_url; // its URL
    Preview m_last;
    QPointer<QProcess> m_process;
    QStringList m_extraTmp; // second clones (remote marketplace sources)
};

} // namespace skyrix
