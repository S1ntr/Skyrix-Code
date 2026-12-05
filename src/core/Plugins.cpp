#include "core/Plugins.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVariantMap>

#include "core/Tr.h"

namespace skyrix {

namespace {

QString tr(const char *s) { return trIn({"skyrix::Plugins", "skyrix"}, s); }

QJsonObject readJsonFile(const QString &path, QString *error = nullptr)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError && error)
        *error = pe.errorString();
    return doc.object();
}

QStringList asList(const QJsonValue &v)
{
    QStringList out;
    if (v.isString())
        out << v.toString();
    for (const auto &e : v.toArray())
        if (e.isString())
            out << e.toString();
    return out;
}

// A manifest path ("./x", "." for skills) inside the plugin; empty with a warning otherwise.
QString resolve(const QString &root, const QString &rel, bool allowDot, QStringList *warnings,
                const QString &what)
{
    const bool dot = allowDot && (rel == QLatin1String(".") || rel == QLatin1String("./"));
    if (!dot && !rel.startsWith(QLatin1String("./"))) {
        warnings->append(tr("%1: the path must start with ./ (%2)").arg(what, rel));
        return {};
    }
    if (rel.split(QLatin1Char('/')).contains(QStringLiteral(".."))) {
        warnings->append(tr("%1: the path leaves the plugin (%2)").arg(what, rel));
        return {};
    }
    const QString abs = QDir::cleanPath(QDir(root).filePath(dot ? QStringLiteral(".") : rel));
    if (!QFileInfo::exists(abs)) {
        warnings->append(tr("%1: not found (%2)").arg(what, rel));
        return {};
    }
    return abs;
}

QString frontValue(const QString &text, const QString &key)
{
    if (!text.startsWith(QLatin1String("---")))
        return {};
    const qsizetype end = text.indexOf(QLatin1String("\n---"), 3);
    const QString head = text.mid(3, end < 0 ? 0 : end - 3);
    for (const QString &line : head.split(QLatin1Char('\n'))) {
        const qsizetype c = line.indexOf(QLatin1Char(':'));
        if (c > 0 && line.left(c).trimmed() == key) {
            QString v = line.mid(c + 1).trimmed();
            if (v.size() >= 2 &&
                (v.startsWith(QLatin1Char('"')) || v.startsWith(QLatin1Char('\''))))
                v = v.mid(1, v.size() - 2);
            return v;
        }
    }
    return {};
}

void addCommandFile(Plugin &p, const QString &file, const QString &name)
{
    QFile f(file);
    QString head;
    if (f.open(QIODevice::ReadOnly))
        head = QString::fromUtf8(f.read(4096));
    PluginCommand c;
    c.name = p.name + QLatin1Char(':') + name.toLower();
    c.path = file;
    c.description = frontValue(head, QStringLiteral("description"));
    c.argumentHint = frontValue(head, QStringLiteral("argument-hint"));
    p.commands.append(c);
}

// Commands of a folder: sub-folders add to the name ("git/commit.md" → "git:commit").
void addCommandDir(Plugin &p, const QString &dir)
{
    QDirIterator it(dir, {QStringLiteral("*.md")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        QString rel = QDir(dir).relativeFilePath(file);
        rel.chop(3);
        addCommandFile(p, file, rel.replace(QLatin1Char('/'), QLatin1Char(':')));
    }
}

void mergeHooks(QJsonObject &into, const QJsonObject &events)
{
    for (auto it = events.begin(); it != events.end(); ++it) {
        QJsonArray list = into.value(it.key()).toArray();
        for (const auto &v : it.value().toArray())
            list.append(v);
        into.insert(it.key(), list);
    }
}

// A plugin's MCP file: {"mcpServers": {...}} or the server map itself.
QJsonObject serversOf(const QJsonObject &o)
{
    return o.contains("mcpServers") ? o.value("mcpServers").toObject() : o;
}

QString safeName(QString n)
{
    n = n.trimmed().toLower();
    static const QRegularExpression bad(QStringLiteral("[^a-z0-9._-]+"));
    n.replace(bad, QStringLiteral("-"));
    while (n.startsWith(QLatin1Char('.')) || n.startsWith(QLatin1Char('-')))
        n.remove(0, 1);
    return n.left(64);
}

struct Registry {
    QMutex mutex;
    QString dir;
    bool loaded = false;
    QList<Plugin> plugins;
};
Registry &registry()
{
    static Registry r;
    return r;
}

QString stateFile(const QString &dir)
{
    return QFileInfo(dir).absolutePath() + QStringLiteral("/plugins.json");
}

QSet<QString> readDisabled(const QString &dir)
{
    QSet<QString> out;
    for (const QString &n : asList(readJsonFile(stateFile(dir)).value("disabled")))
        out.insert(n);
    return out;
}

} // namespace

// --- One plugin ----------------------------------------------------------------------

QString Plugin::dataDir() const
{
    return QFileInfo(pluginsDir()).absolutePath() + QStringLiteral("/plugin-data/") +
           safeName(name);
}

Plugin readPlugin(const QString &dir, const QString &fallbackName)
{
    Plugin p;
    p.dir = QDir::cleanPath(dir);
    QString parseError;
    const QString manifestPath = QDir(dir).filePath(QStringLiteral(".claude-plugin/plugin.json"));
    const QJsonObject m = readJsonFile(manifestPath, &parseError);
    if (!parseError.isEmpty()) {
        p.error = tr("plugin.json is not valid JSON: %1").arg(parseError);
        return p;
    }
    p.name = safeName(m.value("name").toString(fallbackName.isEmpty() ? QFileInfo(dir).fileName()
                                                                      : fallbackName));
    // Shown as written ("Review Kit"); the safe name is for folders and namespaces.
    p.displayName = m.value("displayName").toString(m.value("name").toString(p.name)).trimmed();
    p.version = m.value("version").toString();
    p.description = m.value("description").toString();
    const QJsonValue author = m.value("author");
    p.author = author.isObject() ? author.toObject().value("name").toString() : author.toString();
    if (p.name.isEmpty()) {
        p.error = tr("The plugin has no name.");
        return p;
    }
    const QDir root(dir);
    QStringList &w = p.warnings;

    // Skills: the default folder plus the manifest's.
    if (QFileInfo(root.filePath(QStringLiteral("skills"))).isDir())
        p.skillRoots << QDir::cleanPath(root.filePath(QStringLiteral("skills")));
    for (const QString &rel : asList(m.value("skills")))
        if (const QString abs = resolve(dir, rel, true, &w, QStringLiteral("skills"));
            !abs.isEmpty())
            if (!p.skillRoots.contains(abs))
                p.skillRoots << abs;

    // Commands: the manifest's replace the default folder.
    const QJsonValue cmds = m.value("commands");
    if (cmds.isObject()) {
        const QJsonObject map = cmds.toObject();
        for (auto it = map.begin(); it != map.end(); ++it) {
            const QJsonObject e = it.value().toObject();
            if (e.contains("content")) {
                PluginCommand c;
                c.name = p.name + QLatin1Char(':') + it.key().toLower();
                c.content = e.value("content").toString();
                c.description = e.value("description").toString();
                c.argumentHint = e.value("argumentHint").toString();
                p.commands.append(c);
            } else if (const QString abs = resolve(dir, e.value("source").toString(), false, &w,
                                                   QStringLiteral("commands"));
                       !abs.isEmpty()) {
                addCommandFile(p, abs, it.key());
                if (!e.value("description").toString().isEmpty())
                    p.commands.last().description = e.value("description").toString();
                if (!e.value("argumentHint").toString().isEmpty())
                    p.commands.last().argumentHint = e.value("argumentHint").toString();
            }
        }
    } else if (!cmds.isUndefined()) {
        for (const QString &rel : asList(cmds)) {
            const QString abs = resolve(dir, rel, false, &w, QStringLiteral("commands"));
            if (abs.isEmpty())
                continue;
            if (QFileInfo(abs).isDir())
                addCommandDir(p, abs);
            else
                addCommandFile(p, abs, QFileInfo(abs).completeBaseName());
        }
    } else if (QFileInfo(root.filePath(QStringLiteral("commands"))).isDir()) {
        addCommandDir(p, root.filePath(QStringLiteral("commands")));
    }

    // Agents: the manifest's files replace the default folder.
    if (m.contains("agents")) {
        for (const QString &rel : asList(m.value("agents"))) {
            const QString abs = resolve(dir, rel, false, &w, QStringLiteral("agents"));
            if (abs.isEmpty())
                continue;
            if (QFileInfo(abs).isDir()) {
                for (const QFileInfo &fi :
                     QDir(abs).entryInfoList({QStringLiteral("*.md")}, QDir::Files, QDir::Name))
                    p.agentFiles << fi.filePath();
            } else {
                p.agentFiles << abs;
            }
        }
    } else {
        for (const QFileInfo &fi :
             QDir(root.filePath(QStringLiteral("agents")))
                 .entryInfoList({QStringLiteral("*.md")}, QDir::Files, QDir::Name))
            p.agentFiles << fi.filePath();
    }

    // Hooks: hooks/hooks.json, then files and inline maps of the manifest.
    const QString defaultHooks = root.filePath(QStringLiteral("hooks/hooks.json"));
    if (QFileInfo::exists(defaultHooks))
        mergeHooks(p.hooks, readJsonFile(defaultHooks).value("hooks").toObject());
    const QJsonValue hooks = m.value("hooks");
    const QJsonArray hookItems = hooks.isArray() ? hooks.toArray() : QJsonArray{hooks};
    for (const auto &h : hookItems) {
        if (h.isString()) {
            if (const QString abs = resolve(dir, h.toString(), false, &w, QStringLiteral("hooks"));
                !abs.isEmpty()) {
                const QJsonObject o = readJsonFile(abs);
                if (!o.value("hooks").isObject())
                    w << tr("hooks: %1 has no \"hooks\" object").arg(h.toString());
                mergeHooks(p.hooks, o.value("hooks").toObject());
            }
        } else if (h.isObject()) {
            mergeHooks(p.hooks, h.toObject());
        }
    }

    // MCP servers: .mcp.json, then the manifest's files and maps (later names win).
    const QString defaultMcp = root.filePath(QStringLiteral(".mcp.json"));
    if (QFileInfo::exists(defaultMcp)) {
        const QJsonObject s = serversOf(readJsonFile(defaultMcp));
        for (auto it = s.begin(); it != s.end(); ++it)
            p.mcpServers.insert(it.key(), it.value());
    }
    const QJsonValue mcp = m.value("mcpServers");
    const QJsonArray mcpItems = mcp.isArray() ? mcp.toArray() : QJsonArray{mcp};
    for (const auto &e : mcpItems) {
        QJsonObject s;
        if (e.isString()) {
            const QString rel = e.toString();
            if (rel.startsWith(QLatin1String("https://")) || rel.endsWith(QLatin1String(".mcpb")) ||
                rel.endsWith(QLatin1String(".dxt"))) {
                w << tr("mcpServers: bundles are not supported (%1)").arg(rel);
                continue;
            }
            if (const QString abs = resolve(dir, rel, false, &w, QStringLiteral("mcpServers"));
                !abs.isEmpty())
                s = serversOf(readJsonFile(abs));
        } else if (e.isObject()) {
            s = e.toObject();
        }
        for (auto it = s.begin(); it != s.end(); ++it)
            p.mcpServers.insert(it.key(), it.value());
    }
    return p;
}

QString expandPluginVars(QString text, const Plugin &plugin, const QString &projectRoot)
{
    if (!text.contains(QLatin1String("${CLAUDE_")))
        return text;
    text.replace(QStringLiteral("${CLAUDE_PLUGIN_ROOT}"), QDir::toNativeSeparators(plugin.dir));
    if (text.contains(QLatin1String("${CLAUDE_PLUGIN_DATA}"))) {
        QDir().mkpath(plugin.dataDir()); // created on first reference
        text.replace(QStringLiteral("${CLAUDE_PLUGIN_DATA}"),
                     QDir::toNativeSeparators(plugin.dataDir()));
    }
    if (!projectRoot.isEmpty())
        text.replace(QStringLiteral("${CLAUDE_PROJECT_DIR}"),
                     QDir::toNativeSeparators(projectRoot));
    return text;
}

QStringList pluginSkillDirs(const Plugin &plugin)
{
    QStringList out;
    for (const QString &root : plugin.skillRoots) {
        if (QFileInfo::exists(root + QStringLiteral("/SKILL.md"))) {
            out << root;
            continue;
        }
        for (const QFileInfo &fi :
             QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            if (QFileInfo::exists(fi.filePath() + QStringLiteral("/SKILL.md")))
                out << fi.filePath();
    }
    return out;
}

QVariantMap pluginSummary(const Plugin &p)
{
    QStringList skills, commands, agents, servers;
    for (const QString &d : pluginSkillDirs(p))
        skills << QFileInfo(d).fileName();
    for (const PluginCommand &c : p.commands)
        commands << QLatin1Char('/') + c.name;
    for (const QString &a : p.agentFiles)
        agents << QFileInfo(a).completeBaseName();
    for (auto it = p.mcpServers.begin(); it != p.mcpServers.end(); ++it)
        servers << it.key();
    return {{"name", p.name},
            {"displayName", p.displayName},
            {"version", p.version},
            {"description", p.description},
            {"author", p.author},
            {"source", p.source},
            {"enabled", p.enabled},
            {"skills", skills},
            {"commands", commands},
            {"agents", agents},
            {"hooks", QStringList(p.hooks.keys())},
            {"mcpServers", servers},
            {"warnings", p.warnings},
            {"error", p.error}};
}

// --- Installed plugins ---------------------------------------------------------------

void setPluginsDir(const QString &dir)
{
    Registry &r = registry();
    QMutexLocker lock(&r.mutex);
    r.dir = QDir::cleanPath(dir);
    r.loaded = false;
}

QString pluginsDir()
{
    Registry &r = registry();
    QMutexLocker lock(&r.mutex);
    return r.dir;
}

void reloadPlugins()
{
    Registry &r = registry();
    QMutexLocker lock(&r.mutex);
    r.loaded = false;
}

QList<Plugin> installedPlugins()
{
    Registry &r = registry();
    QMutexLocker lock(&r.mutex);
    if (r.loaded || r.dir.isEmpty())
        return r.plugins;
    r.plugins.clear();
    const QSet<QString> disabled = readDisabled(r.dir);
    for (const QFileInfo &fi :
         QDir(r.dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (fi.fileName().startsWith(QLatin1Char('.')))
            continue; // temporary clones
        Plugin p = readPlugin(fi.filePath(), fi.fileName());
        p.source = readJsonFile(fi.filePath() + QStringLiteral("/.skyrix-plugin.json"))
                       .value("source")
                       .toString();
        p.enabled = !disabled.contains(p.name);
        r.plugins.append(p);
    }
    r.loaded = true;
    return r.plugins;
}

QList<Plugin> enabledPlugins()
{
    QList<Plugin> out;
    for (const Plugin &p : installedPlugins())
        if (p.enabled && p.error.isEmpty())
            out << p;
    return out;
}

void setPluginEnabled(const QString &name, bool enabled)
{
    const QString dir = pluginsDir();
    if (dir.isEmpty())
        return;
    QSet<QString> disabled = readDisabled(dir);
    if (enabled)
        disabled.remove(name);
    else
        disabled.insert(name);
    QStringList list(disabled.begin(), disabled.end());
    list.sort();
    QDir().mkpath(QFileInfo(stateFile(dir)).absolutePath());
    QFile f(stateFile(dir));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(
            QJsonDocument(QJsonObject{{"disabled", QJsonArray::fromStringList(list)}}).toJson());
    reloadPlugins();
}

// --- Marketplaces and git --------------------------------------------------------------

QString gitCloneUrl(const QString &input)
{
    QString text = input.trimmed();
    static const QRegularExpression shorthand(QStringLiteral("^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$"));
    if (shorthand.match(text).hasMatch())
        return QStringLiteral("https://github.com/") + text + QStringLiteral(".git");
    const QUrl url(text);
    if (url.host().toLower() == QLatin1String("github.com")) {
        const QStringList p = url.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (p.size() >= 2) {
            QString repo = p[1];
            if (repo.endsWith(QLatin1String(".git")))
                repo.chop(4);
            return QStringLiteral("https://github.com/%1/%2.git").arg(p[0], repo);
        }
    }
    return text;
}

QList<MarketplaceEntry> parseMarketplace(const QJsonObject &json)
{
    QList<MarketplaceEntry> out;
    const QString pluginRoot = json.value("metadata").toObject().value("pluginRoot").toString();
    for (const auto &v : json.value("plugins").toArray()) {
        const QJsonObject o = v.toObject();
        MarketplaceEntry e;
        e.name = safeName(o.value("name").toString());
        e.description = o.value("description").toString();
        if (e.name.isEmpty())
            continue;
        const QJsonValue src = o.value("source");
        if (src.isString()) {
            QString rel = src.toString();
            if (!rel.startsWith(QLatin1String("./")) && !pluginRoot.isEmpty())
                rel = pluginRoot + QLatin1Char('/') + rel;
            if (rel.startsWith(QLatin1String("./")))
                rel = rel.mid(2);
            while (rel.endsWith(QLatin1Char('/')))
                rel.chop(1);
            if (rel.split(QLatin1Char('/')).contains(QStringLiteral("..")))
                continue;
            e.path = rel == QLatin1String(".") ? QString() : rel;
        } else {
            const QJsonObject s = src.toObject();
            const QString type = s.value("source").toString();
            e.ref = s.value("ref").toString();
            if (type == QLatin1String("github"))
                e.gitUrl = gitCloneUrl(s.value("repo").toString());
            else if (type == QLatin1String("git-subdir")) {
                e.gitUrl = gitCloneUrl(s.value("url").toString());
                e.gitPath = s.value("path").toString();
            } else if (type == QLatin1String("url") || type == QLatin1String("git"))
                e.gitUrl = s.value("url").toString();
            else
                e.unsupported = type.isEmpty() ? QStringLiteral("?") : type;
            if (e.gitUrl.isEmpty() && e.unsupported.isEmpty())
                e.unsupported = type;
            if (e.gitPath.split(QLatin1Char('/')).contains(QStringLiteral("..")))
                continue;
        }
        out << e;
    }
    std::sort(out.begin(), out.end(),
              [](const MarketplaceEntry &a, const MarketplaceEntry &b) { return a.name < b.name; });
    return out;
}

// --- Installer -------------------------------------------------------------------------

PluginInstaller::PluginInstaller(QString git, QObject *parent)
    : QObject(parent), m_git(std::move(git))
{
}

PluginInstaller::~PluginInstaller()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(2000);
    }
    discard();
}

void PluginInstaller::discard()
{
    if (!m_tmp.isEmpty())
        QDir(m_tmp).removeRecursively();
    for (const QString &d : std::as_const(m_extraTmp))
        QDir(d).removeRecursively();
    m_tmp.clear();
    m_extraTmp.clear();
    m_last = {};
}

void PluginInstaller::clone(const QString &url, const QString &ref,
                            std::function<void(const QString &, const QString &)> done)
{
    const QString base = pluginsDir();
    if (base.isEmpty())
        return done({}, tr("No plugins folder."));
    QDir().mkpath(base);
    const QString dir =
        base + QStringLiteral("/.clone-") + QUuid::createUuid().toString(QUuid::Id128).left(12);
    auto *proc = new QProcess(this);
    m_process = proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"),
               QStringLiteral("0")); // never wait for a password
    proc->setProcessEnvironment(env);
    // core.longpaths: Windows refuses deep paths otherwise (some marketplaces have them).
    QStringList args{QStringLiteral("-c"),    QStringLiteral("core.longpaths=true"),
                     QStringLiteral("clone"), QStringLiteral("--depth"),
                     QStringLiteral("1"),     QStringLiteral("--quiet")};
    if (!ref.isEmpty())
        args << QStringLiteral("--branch") << ref;
    args << QStringLiteral("--") << url << dir;
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, proc, [proc] { proc->kill(); });
    timer->start(180000);
    auto finished = std::make_shared<bool>(false);
    connect(proc, &QProcess::errorOccurred, this,
            [this, proc, done, finished, dir](QProcess::ProcessError e) {
                if (e != QProcess::FailedToStart || *finished)
                    return;
                *finished = true;
                proc->deleteLater();
                m_busy = false;
                QDir(dir).removeRecursively();
                done({}, tr("Git is not installed; plugins are installed with git."));
            });
    connect(proc, &QProcess::finished, this,
            [this, proc, done, finished, dir, url](int code, QProcess::ExitStatus st) {
                if (*finished)
                    return;
                *finished = true;
                proc->deleteLater();
                m_busy = false;
                if (st != QProcess::NormalExit || code != 0) {
                    QString why = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                    QDir(dir).removeRecursively();
                    if (why.isEmpty())
                        why = tr("git clone stopped (timeout or error %1).").arg(code);
                    return done({}, tr("%1 could not be cloned: %2").arg(url, why.left(400)));
                }
                done(dir, {});
            });
    m_busy = true;
    proc->start(m_git, args);
}

PluginInstaller::Preview PluginInstaller::read(const QString &dir, const QString &url,
                                               const QString &subPath)
{
    Preview pv;
    pv.url = url;
    const QString root = subPath.isEmpty() ? dir : QDir(dir).filePath(subPath);
    if (!QFileInfo(root).isDir()) {
        pv.error = tr("%1 has no folder %2.").arg(url, subPath);
        return pv;
    }
    const QString market = QDir(root).filePath(QStringLiteral(".claude-plugin/marketplace.json"));
    const bool hasManifest =
        QFileInfo::exists(QDir(root).filePath(QStringLiteral(".claude-plugin/plugin.json")));
    if (QFileInfo::exists(market) && !hasManifest) {
        pv.choices = parseMarketplace(readJsonFile(market));
        if (pv.choices.isEmpty())
            pv.error = tr("The marketplace lists no plugins.");
        return pv;
    }
    QString fallback = QFileInfo(QUrl(url).path()).fileName();
    if (fallback.endsWith(QLatin1String(".git")))
        fallback.chop(4);
    if (!subPath.isEmpty())
        fallback = QFileInfo(subPath).fileName();
    pv.plugin = readPlugin(root, fallback);
    pv.plugin.source = url + (subPath.isEmpty() ? QString() : QLatin1Char('#') + subPath);
    const Plugin &p = pv.plugin;
    if (p.error.isEmpty() && !hasManifest && pluginSkillDirs(p).isEmpty() && p.commands.isEmpty() &&
        p.agentFiles.isEmpty() && p.hooks.isEmpty() && p.mcpServers.isEmpty())
        pv.error = tr("No plugin here: no .claude-plugin/plugin.json and no skills, commands, "
                      "agents, hooks or MCP servers.");
    return pv;
}

void PluginInstaller::preview(const QString &link, Done done)
{
    discard();
    // A GitHub folder link (…/tree/<ref>/<path>) installs that folder.
    QString ref, sub;
    const QUrl u(link.trimmed());
    if (u.host().toLower() == QLatin1String("github.com")) {
        const QStringList p = u.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (p.size() >= 4 && p[2] == QLatin1String("tree")) {
            ref = p[3];
            sub = p.mid(4).join(QLatin1Char('/'));
        }
    }
    const QString url = gitCloneUrl(link);
    if (url.isEmpty()) {
        Preview pv;
        pv.error = tr("Paste a git URL or owner/repo.");
        return done(pv);
    }
    clone(url, ref, [this, done, url, sub](const QString &dir, const QString &error) {
        if (!error.isEmpty()) {
            Preview pv;
            pv.url = url;
            pv.error = error;
            m_last = pv;
            return done(pv);
        }
        m_tmp = dir;
        m_url = url;
        m_last = read(dir, url, sub);
        done(m_last);
    });
}

void PluginInstaller::choose(const QString &name, Done done)
{
    MarketplaceEntry entry;
    bool found = false;
    for (const MarketplaceEntry &e : std::as_const(m_last.choices))
        if (e.name == name) {
            entry = e;
            found = true;
        }
    Preview pv;
    pv.url = m_url;
    if (!found || m_tmp.isEmpty()) {
        pv.error = tr("Pick a plugin from the list.");
        return done(pv);
    }
    if (!entry.unsupported.isEmpty()) {
        pv.error = tr("“%1” comes from a %2 source, which Skyrix cannot install yet.")
                       .arg(name, entry.unsupported);
        return done(pv);
    }
    if (entry.gitUrl.isEmpty()) {
        m_last = read(m_tmp, m_url, entry.path);
        m_last.plugin.name = m_last.plugin.name.isEmpty() ? entry.name : m_last.plugin.name;
        return done(m_last);
    }
    clone(entry.gitUrl, entry.ref, [this, done, entry](const QString &dir, const QString &error) {
        Preview r;
        if (!error.isEmpty()) {
            r.url = entry.gitUrl;
            r.error = error;
            return done(r);
        }
        m_extraTmp << dir;
        r = read(dir, entry.gitUrl, entry.gitPath);
        m_last = r;
        done(r);
    });
}

QString PluginInstaller::install(QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return QString();
    };
    if (!m_last.ok())
        return fail(m_last.error.isEmpty() ? tr("Nothing to install.") : m_last.error);
    const Plugin &p = m_last.plugin;
    const QString base = pluginsDir();
    const QString target = base + QLatin1Char('/') + p.name;
    const QString staging =
        base + QStringLiteral("/.staging-") + QUuid::createUuid().toString(QUuid::Id128).left(12);
    // The plugin's folder moves out of the clone (same volume: a rename, no copying).
    if (!QDir().rename(p.dir, staging))
        return fail(tr("The plugin could not be moved into place."));
    QDir(staging + QStringLiteral("/.git")).removeRecursively();
    const QString source = p.source;
    QFile meta(staging + QStringLiteral("/.skyrix-plugin.json"));
    if (meta.open(QIODevice::WriteOnly))
        meta.write(
            QJsonDocument(
                QJsonObject{{"source", source},
                            {"installedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}})
                .toJson());
    meta.close();
    const QString old =
        target + QStringLiteral(".old-") + QUuid::createUuid().toString(QUuid::Id128).left(8);
    const bool replacing = QFileInfo::exists(target);
    if (replacing && !QDir().rename(target, old)) {
        QDir(staging).removeRecursively();
        return fail(tr("The installed “%1” is in use and could not be replaced.").arg(p.name));
    }
    if (!QDir().rename(staging, target)) {
        if (replacing)
            QDir().rename(old, target);
        QDir(staging).removeRecursively();
        return fail(tr("The plugin could not be moved into place."));
    }
    if (replacing)
        QDir(old).removeRecursively();
    const QString name = p.name;
    discard();
    reloadPlugins();
    return name;
}

void PluginInstaller::update(const QString &name, std::function<void(const QString &)> done)
{
    QString source;
    for (const Plugin &p : installedPlugins())
        if (p.name == name)
            source = p.source;
    if (source.isEmpty())
        return done(
            tr("“%1” was not installed from git; there is nothing to update from.").arg(name));
    const QString url = source.section(QLatin1Char('#'), 0, 0);
    const QString sub = source.section(QLatin1Char('#'), 1);
    discard();
    clone(url, {}, [this, done, url, sub, name](const QString &dir, const QString &error) {
        if (!error.isEmpty())
            return done(error);
        m_tmp = dir;
        m_url = url;
        m_last = read(dir, url, sub);
        if (m_last.ok() && m_last.plugin.name != name)
            m_last.plugin.name = name; // keep the installed name
        QString err;
        install(&err);
        done(err);
    });
}

bool PluginInstaller::remove(const QString &name, QString *error)
{
    const QString base = pluginsDir();
    if (base.isEmpty() || name.isEmpty() || name.contains(QLatin1Char('/')) ||
        name.startsWith(QLatin1Char('.'))) {
        if (error)
            *error = tr("No such plugin.");
        return false;
    }
    Plugin p;
    p.name = name;
    const bool ok = QDir(base + QLatin1Char('/') + name).removeRecursively();
    QDir(p.dataDir()).removeRecursively();
    reloadPlugins();
    if (!ok && error)
        *error = tr("“%1” could not be removed (a file is in use).").arg(name);
    return ok;
}

} // namespace skyrix
