#include "app/McpController.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QUrl>

#include "mcp/McpHost.h"

namespace skyrix {

McpController::McpController(McpHost *host, std::function<QString()> currentRoot, QObject *parent)
    : QObject(parent), m_host(host), m_root(std::move(currentRoot))
{
    connect(host, &McpHost::changed, this, [this](const QString &root) {
        if (root == m_root())
            emit changed();
    });
}

QVariantList McpController::servers() const { return m_host->servers(m_root()); }
int McpController::pendingCount() const { return m_host->pendingApprovals(m_root()); }
QStringList McpController::configErrors() const { return m_host->configErrors(m_root()); }
QString McpController::userConfigPath() const { return m_host->userConfigPath(); }

void McpController::approve(const QString &name) { m_host->approve(m_root(), name); }
void McpController::deny(const QString &name) { m_host->deny(m_root(), name); }
void McpController::restart(const QString &name) { m_host->restart(m_root(), name); }
void McpController::reload()
{
    if (const QString root = m_root(); !root.isEmpty())
        m_host->ensure(root);
    emit changed();
}
void McpController::signIn(const QString &name) { m_host->signIn(m_root(), name); }
void McpController::cancelSignIn(const QString &name) { m_host->cancelSignIn(m_root(), name); }
void McpController::signOut(const QString &name) { m_host->signOut(m_root(), name); }

void McpController::openConfig(const QString &scope)
{
    const QString root = m_root();
    const QString path = scope == QLatin1String("project")
                             ? (root.isEmpty() ? QString() : QDir(root).filePath(".mcp.json"))
                             : m_host->userConfigPath();
    if (path.isEmpty())
        return;
    if (!QFileInfo::exists(path)) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write("{\n  \"mcpServers\": {}\n}\n");
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    // Edits are read when a turn starts; re-read now too, for the panel.
    if (!root.isEmpty())
        m_host->ensure(root);
}

QString McpController::projectConfigPath() const
{
    return m_host->configPath(m_root(), QStringLiteral("project"));
}

namespace {

QStringList lines(const QString &text)
{
    QStringList out;
    for (const QString &l : text.split(QLatin1Char('\n')))
        if (const QString t = l.trimmed(); !t.isEmpty())
            out << t;
    return out;
}

} // namespace

QVariantMap McpController::entry(const QString &scope, const QString &name) const
{
    const QJsonObject o = readMcpEntry(m_host->configPath(m_root(), scope), name);
    QString type = o.value("type").toString(QStringLiteral("stdio")).toLower();
    if (!o.contains("type") && !o.contains("command") && o.contains("url"))
        type = QStringLiteral("http");
    if (type != QLatin1String("sse") && type != QLatin1String("stdio"))
        type = QStringLiteral("http");
    QStringList args, env, headers;
    for (const auto &a : o.value("args").toArray())
        args << a.toString();
    const QJsonObject e = o.value("env").toObject();
    for (auto it = e.begin(); it != e.end(); ++it)
        env << it.key() + QLatin1Char('=') + it.value().toString();
    const QJsonObject h = o.value("headers").toObject();
    for (auto it = h.begin(); it != h.end(); ++it)
        headers << it.key() + QStringLiteral(": ") + it.value().toString();
    const QString nl(QLatin1Char('\n'));
    return {{"name", name},
            {"scope", scope},
            {"type", type},
            {"command", o.value("command").toString()},
            {"args", args.join(nl)},
            {"env", env.join(nl)},
            {"url", o.value("url").toString()},
            {"headers", headers.join(nl)},
            {"disabled", o.value("disabled").toBool()}};
}

QString McpController::save(const QString &scope, const QString &oldName, const QVariantMap &form)
{
    const QString root = m_root();
    const QString path = m_host->configPath(root, scope);
    if (path.isEmpty())
        return tr("Open a project first.");
    const QString name = form.value("name").toString().trimmed();
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_.-]+$"));
    if (!valid.match(name).hasMatch())
        return tr("Use letters, digits, - and _ for the name.");
    const QString type = form.value("type").toString();
    // What was in the entry stays unless the form sets it (keys other apps added).
    QJsonObject o = oldName.isEmpty() ? QJsonObject() : readMcpEntry(path, oldName);
    for (const char *k : {"type", "command", "args", "env", "url", "headers"})
        o.remove(QLatin1String(k));
    if (type == QLatin1String("stdio")) {
        const QString command = form.value("command").toString().trimmed();
        if (command.isEmpty())
            return tr("Enter the command that starts the server.");
        o.insert("command", command);
        const QStringList args = lines(form.value("args").toString());
        if (!args.isEmpty())
            o.insert("args", QJsonArray::fromStringList(args));
        QJsonObject env;
        for (const QString &l : lines(form.value("env").toString())) {
            const qsizetype eq = l.indexOf(QLatin1Char('='));
            if (eq <= 0)
                return tr("Environment lines are KEY=value (\"%1\").").arg(l);
            env.insert(l.left(eq).trimmed(), l.mid(eq + 1).trimmed());
        }
        if (!env.isEmpty())
            o.insert("env", env);
    } else {
        const QString url = form.value("url").toString().trimmed();
        const QString scheme = QUrl(url).scheme();
        if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
            return tr("Enter the server's http(s) address.");
        o.insert("type",
                 type == QLatin1String("sse") ? QStringLiteral("sse") : QStringLiteral("http"));
        o.insert("url", url);
        QJsonObject headers;
        for (const QString &l : lines(form.value("headers").toString())) {
            const qsizetype colon = l.indexOf(QLatin1Char(':'));
            if (colon <= 0)
                return tr("Header lines are Name: value (\"%1\").").arg(l);
            headers.insert(l.left(colon).trimmed(), l.mid(colon + 1).trimmed());
        }
        if (!headers.isEmpty())
            o.insert("headers", headers);
    }
    if (form.value("disabled").toBool())
        o.insert("disabled", true);
    else
        o.remove("disabled");
    if (const QString error = writeMcpEntry(path, oldName, name, o); !error.isEmpty())
        return error;
    if (!root.isEmpty()) {
        m_host->ensure(root);
        if (scope == QLatin1String("project"))
            m_host->approve(root, name); // the user wrote it here
    }
    emit changed();
    return {};
}

QString McpController::remove(const QString &scope, const QString &name)
{
    const QString error = removeMcpEntry(m_host->configPath(m_root(), scope), name);
    if (error.isEmpty() && !m_root().isEmpty())
        m_host->ensure(m_root());
    emit changed();
    return error;
}

QString McpController::setDisabled(const QString &scope, const QString &name, bool disabled)
{
    const QString path = m_host->configPath(m_root(), scope);
    QJsonObject o = readMcpEntry(path, name);
    if (o.isEmpty())
        return tr("The server is no longer in its file.");
    if (disabled)
        o.insert("disabled", true);
    else
        o.remove("disabled");
    const QString error = writeMcpEntry(path, name, name, o);
    if (error.isEmpty() && !m_root().isEmpty())
        m_host->ensure(m_root());
    emit changed();
    return error;
}

} // namespace skyrix
