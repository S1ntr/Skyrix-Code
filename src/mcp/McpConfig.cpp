#include "mcp/McpConfig.h"

#include "core/Plugins.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QUrl>

namespace skyrix {

namespace {

// Expands ${VAR} and ${VAR:-default}; a variable that is not set and has no default
// is reported in `missing`.
QString expand(const QString &in, const EnvLookup &env, QStringList &missing)
{
    static const QRegularExpression var(
        QStringLiteral("\\$\\{([A-Za-z_][A-Za-z0-9_]*)(:-([^}]*))?\\}"));
    QString out;
    qsizetype last = 0;
    auto it = var.globalMatch(in);
    while (it.hasNext()) {
        const auto m = it.next();
        out += in.mid(last, m.capturedStart() - last);
        const std::optional<QString> value = env(m.captured(1));
        if (value && !value->isEmpty())
            out += *value;
        else if (m.capturedLength(2) > 0)
            out += m.captured(3);
        else if (value)
            out += *value; // set but empty
        else
            missing << m.captured(1);
        last = m.capturedEnd();
    }
    return out + in.mid(last);
}

QMap<QString, QString> stringMap(const QJsonValue &v, const EnvLookup &env, QStringList &missing)
{
    QMap<QString, QString> out;
    const QJsonObject o = v.toObject();
    for (auto it = o.begin(); it != o.end(); ++it)
        out.insert(it.key(), expand(it.value().isString() ? it.value().toString()
                                                          : it.value().toVariant().toString(),
                                    env, missing));
    return out;
}

EnvLookup systemEnv()
{
    return [e = QProcessEnvironment::systemEnvironment()](
               const QString &name) -> std::optional<QString> {
        if (!e.contains(name))
            return std::nullopt;
        return e.value(name);
    };
}

} // namespace

QString McpServerConfig::fingerprint() const
{
    QJsonObject o{{"t", int(transport)},
                  {"c", command},
                  {"a", QJsonArray::fromStringList(args)},
                  {"w", cwd},
                  {"u", url}};
    QJsonObject e, h;
    for (auto it = env.begin(); it != env.end(); ++it)
        e.insert(it.key(), it.value());
    for (auto it = headers.begin(); it != headers.end(); ++it)
        h.insert(it.key(), it.value());
    o.insert("e", e);
    // Where sign-in goes is part of what the user approves (only when set: older approvals stay).
    if (!oauth.clientId.isEmpty() || !oauth.authServerMetadataUrl.isEmpty())
        o.insert("o", QJsonObject{{"id", oauth.clientId}, {"as", oauth.authServerMetadataUrl}});
    o.insert("h", h);
    return QString::fromLatin1(
        QCryptographicHash::hash(QJsonDocument(o).toJson(QJsonDocument::Compact),
                                 QCryptographicHash::Sha256)
            .toHex()
            .left(16));
}

QString McpServerConfig::summary() const
{
    if (transport != Transport::Stdio)
        return url;
    QStringList parts{command};
    for (const QString &a : args)
        parts << (a.contains(QLatin1Char(' ')) ? QLatin1Char('"') + a + QLatin1Char('"') : a);
    return parts.join(QLatin1Char(' '));
}

QList<McpServerConfig> parseMcpConfig(const QByteArray &json, const QString &scope,
                                      const EnvLookup &envIn, QString *fileError)
{
    const EnvLookup env = envIn ? envIn : systemEnv();
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (fileError)
            *fileError = pe.error != QJsonParseError::NoError
                             ? QObject::tr("not valid JSON (%1)").arg(pe.errorString())
                             : QObject::tr("expected a JSON object");
        return {};
    }
    QList<McpServerConfig> out;
    const QJsonObject servers = doc.object().value("mcpServers").toObject();
    for (auto it = servers.begin(); it != servers.end(); ++it) {
        McpServerConfig c;
        c.name = it.key();
        c.scope = scope;
        const QJsonObject o = it.value().toObject();
        QStringList missing;
        const QString type = o.value("type").toString().toLower();
        if (type == QLatin1String("http") || type == QLatin1String("streamable-http") ||
            type == QLatin1String("streamablehttp"))
            c.transport = McpServerConfig::Transport::Http;
        else if (type == QLatin1String("sse"))
            c.transport = McpServerConfig::Transport::Sse;
        else if (type.isEmpty() && !o.contains("command") && o.contains("url"))
            c.transport = McpServerConfig::Transport::Http;
        else if (!type.isEmpty() && type != QLatin1String("stdio"))
            c.error = QObject::tr("unknown type \"%1\"").arg(type);

        if (c.transport == McpServerConfig::Transport::Stdio) {
            c.command = expand(o.value("command").toString(), env, missing).trimmed();
            for (const auto &a : o.value("args").toArray())
                c.args << expand(a.toString(), env, missing);
            c.env = stringMap(o.value("env"), env, missing);
            c.cwd = expand(o.value("cwd").toString(), env, missing);
            if (c.command.isEmpty() && c.error.isEmpty())
                c.error = QObject::tr("no command");
        } else {
            c.url = expand(o.value("url").toString(), env, missing).trimmed();
            c.headers = stringMap(o.value("headers"), env, missing);
            const QJsonObject oauth = o.value("oauth").toObject();
            c.oauth.clientId = expand(oauth.value("clientId").toString(), env, missing).trimmed();
            c.oauth.callbackPort = oauth.value("callbackPort").toInt();
            c.oauth.authServerMetadataUrl =
                expand(oauth.value("authServerMetadataUrl").toString(), env, missing).trimmed();
            c.oauth.scopes = oauth.value("scopes").toString().simplified();
            if (c.error.isEmpty() && (c.oauth.callbackPort < 0 || c.oauth.callbackPort > 65535))
                c.error = QObject::tr("oauth.callbackPort is not a port");
            const QString scheme = QUrl(c.url).scheme();
            if (c.error.isEmpty() && scheme != QLatin1String("http") &&
                scheme != QLatin1String("https"))
                c.error = QObject::tr("no http(s) URL");
        }
        if (!it.value().isObject())
            c.error = QObject::tr("expected an object");
        c.disabled = o.value("disabled").toBool();
        if (!missing.isEmpty() && c.error.isEmpty())
            c.error = QObject::tr("environment variable %1 is not set").arg(missing.first());
        out << c;
    }
    return out;
}

QList<McpServerConfig> loadMcpServers(const QString &projectRoot, const QString &userConfigPath,
                                      QStringList *errors, const EnvLookup &env)
{
    QList<McpServerConfig> out;
    auto read = [&](const QString &path, const QString &scope) {
        QFile f(path);
        if (path.isEmpty() || !f.exists() || !f.open(QIODevice::ReadOnly))
            return;
        QString error;
        const QList<McpServerConfig> list = parseMcpConfig(f.readAll(), scope, env, &error);
        if (!error.isEmpty() && errors)
            *errors << QDir::toNativeSeparators(path) + QStringLiteral(": ") + error;
        for (const McpServerConfig &c : list) {
            out.removeIf([&c](const McpServerConfig &o) { return o.name == c.name; });
            out << c;
        }
    };
    // Servers of enabled plugins first: the user's and the project's own replace them by name.
    for (const Plugin &p : enabledPlugins()) {
        if (p.mcpServers.isEmpty())
            continue;
        const EnvLookup pluginEnv = [&p, &projectRoot,
                                     &env](const QString &name) -> std::optional<QString> {
            if (name == QLatin1String("CLAUDE_PLUGIN_ROOT"))
                return QDir::toNativeSeparators(p.dir);
            if (name == QLatin1String("CLAUDE_PLUGIN_DATA")) {
                QDir().mkpath(p.dataDir());
                return QDir::toNativeSeparators(p.dataDir());
            }
            if (name == QLatin1String("CLAUDE_PROJECT_DIR") && !projectRoot.isEmpty())
                return QDir::toNativeSeparators(projectRoot);
            if (env)
                return env(name);
            if (qEnvironmentVariableIsSet(name.toLocal8Bit().constData()))
                return qEnvironmentVariable(name.toLocal8Bit().constData());
            return std::nullopt;
        };
        QString error;
        QList<McpServerConfig> list =
            parseMcpConfig(QJsonDocument(QJsonObject{{"mcpServers", p.mcpServers}}).toJson(),
                           QStringLiteral("plugin"), pluginEnv, &error);
        for (McpServerConfig &c : list) {
            c.env.insert(QStringLiteral("CLAUDE_PLUGIN_ROOT"), QDir::toNativeSeparators(p.dir));
            c.env.insert(QStringLiteral("CLAUDE_PLUGIN_DATA"),
                         QDir::toNativeSeparators(p.dataDir()));
            out.removeIf([&c](const McpServerConfig &o) { return o.name == c.name; });
            out << c;
        }
    }
    read(userConfigPath, QStringLiteral("user"));
    if (!projectRoot.isEmpty())
        read(QDir(projectRoot).filePath(QStringLiteral(".mcp.json")), QStringLiteral("project"));
    return out;
}

QJsonObject userMcpServersForCli(const QList<McpServerConfig> &servers)
{
    auto object = [](const QMap<QString, QString> &map) {
        QJsonObject o;
        for (auto it = map.cbegin(); it != map.cend(); ++it)
            o.insert(it.key(), it.value());
        return o;
    };
    QJsonObject out;
    for (const McpServerConfig &c : servers) {
        // loadMcpServers() replaced user entries the project redefines (scope "project").
        if (c.scope != QLatin1String("user") || c.disabled || !c.error.isEmpty())
            continue;
        QJsonObject e;
        if (c.transport == McpServerConfig::Transport::Stdio) {
            e.insert("command", c.command);
            if (!c.args.isEmpty())
                e.insert("args", QJsonArray::fromStringList(c.args));
            if (!c.env.isEmpty())
                e.insert("env", object(c.env));
        } else {
            e.insert("type", c.transport == McpServerConfig::Transport::Sse
                                 ? QStringLiteral("sse")
                                 : QStringLiteral("http"));
            e.insert("url", c.url);
            if (!c.headers.isEmpty())
                e.insert("headers", object(c.headers));
        }
        out.insert(c.name, e);
    }
    return out.isEmpty() ? QJsonObject() : QJsonObject{{"mcpServers", out}};
}

namespace {

QJsonObject readFileObject(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.exists())
        return {};
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QObject::tr("%1 cannot be read.").arg(QDir::toNativeSeparators(path));
        return {};
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = QObject::tr("%1 is not valid JSON; fix it first.")
                         .arg(QDir::toNativeSeparators(path));
        return {};
    }
    return doc.object();
}

QString writeFileObject(const QString &path, const QJsonObject &o)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        f.write(QJsonDocument(o).toJson(QJsonDocument::Indented)) < 0)
        return QObject::tr("%1 cannot be written.").arg(QDir::toNativeSeparators(path));
    return {};
}

} // namespace

QJsonObject readMcpEntry(const QString &path, const QString &name)
{
    return readFileObject(path, nullptr).value("mcpServers").toObject().value(name).toObject();
}

QString writeMcpEntry(const QString &path, const QString &oldName, const QString &name,
                      const QJsonObject &entry)
{
    QString error;
    QJsonObject file = readFileObject(path, &error);
    if (!error.isEmpty())
        return error;
    QJsonObject servers = file.value("mcpServers").toObject();
    if (name != oldName && servers.contains(name))
        return QObject::tr("A server named “%1” already exists.").arg(name);
    if (!oldName.isEmpty() && oldName != name)
        servers.remove(oldName);
    servers.insert(name, entry);
    file.insert("mcpServers", servers);
    return writeFileObject(path, file);
}

QString removeMcpEntry(const QString &path, const QString &name)
{
    QString error;
    QJsonObject file = readFileObject(path, &error);
    if (!error.isEmpty())
        return error;
    QJsonObject servers = file.value("mcpServers").toObject();
    servers.remove(name);
    file.insert("mcpServers", servers);
    return writeFileObject(path, file);
}

} // namespace skyrix
