#include "tools/McpTools.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>

#include <memory>

#include "mcp/McpHost.h"

namespace skyrix {

namespace {

// A tool call answered later (a server starting, a request in flight). Finishes once.
class LaterJob : public ToolJob {
public:
    using ToolJob::ToolJob;
    void finish(const ToolResult &r)
    {
        if (m_done)
            return;
        m_done = true;
        emit finished(r);
    }
    void cancel() override { m_done = true; }
    bool done() const { return m_done; }

private:
    bool m_done = false;
};

ToolResult failure(const QString &text) { return {text, true, QObject::tr("error")}; }

QString root(const ToolContext &ctx) { return QDir::cleanPath(ctx.projectRoot); }

QVariantMap findServer(McpHost *host, const QString &root, const QString &name)
{
    for (const QVariant &v : host->servers(root))
        if (v.toMap().value("name").toString() == name)
            return v.toMap();
    return {};
}

QString describe(const QVariantMap &s)
{
    QString line = QStringLiteral("- %1 (%2, %3): %4")
                       .arg(s.value("name").toString(), s.value("scope").toString(),
                            s.value("transport").toString(), s.value("state").toString());
    if (s.value("state") == QLatin1String("ready"))
        line += QStringLiteral(" – tools: ") +
                s.value("tools").toStringList().join(QStringLiteral(", "));
    if (!s.value("error").toString().isEmpty())
        line += QStringLiteral(" – error: ") + s.value("error").toString();
    if (s.value("state") == QLatin1String("pending"))
        line += QStringLiteral(" – waits for the user's approval (Session panel or Settings)");
    return line;
}

QString resourceText(const QJsonObject &result)
{
    QStringList parts;
    for (const auto &v : result.value("contents").toArray()) {
        const QJsonObject c = v.toObject();
        if (c.contains("text"))
            parts << c.value("text").toString();
        else
            parts << QObject::tr("[binary %1, %2 KB]")
                         .arg(c.value("mimeType").toString(QStringLiteral("data")))
                         .arg(qMax<qint64>(1, c.value("blob").toString().size() * 3 / 4 / 1024));
    }
    QString out = parts.join(QStringLiteral("\n\n"));
    if (out.size() > 100000)
        out = out.left(100000) + QObject::tr("\n[truncated]");
    return out.isEmpty() ? QObject::tr("(empty)") : out;
}

} // namespace

// --- mcp_servers ------------------------------------------------------------------

QString McpServersTool::description() const
{
    return QStringLiteral(
        "List the MCP servers of this project and the user's: their state, tools (called as "
        "mcp__<server>__<tool>) and errors. Use mcp_add_server to add one, mcp_resources to "
        "see what a server offers to read.");
}

QJsonObject McpServersTool::inputSchema() const
{
    return {{"type", "object"}, {"properties", QJsonObject()}};
}

QString McpServersTool::title(const QJsonObject &) const { return QObject::tr("MCP servers"); }

ToolJob *McpServersTool::start(const QJsonObject &, const ToolContext &ctx, QObject *parent)
{
    if (!m_host)
        return new ImmediateJob(failure(QObject::tr("MCP is not available.")), parent);
    m_host->ensure(root(ctx));
    QStringList lines;
    for (const QVariant &v : m_host->servers(root(ctx)))
        lines << describe(v.toMap());
    for (const QString &e : m_host->configErrors(root(ctx)))
        lines << QStringLiteral("Config error: ") + e;
    if (lines.isEmpty())
        lines << QObject::tr("No MCP servers. Project servers go in %1, the user's in %2.")
                     .arg(QDir::toNativeSeparators(m_host->configPath(root(ctx), "project")),
                          QDir::toNativeSeparators(m_host->userConfigPath()));
    return new ImmediateJob({lines.join(QLatin1Char('\n')), false,
                             countText(m_host->servers(root(ctx)).size(), QObject::tr("1 server"),
                                       QObject::tr("%1 servers"))},
                            parent);
}

// --- mcp_add_server ---------------------------------------------------------------

QString McpAddServerTool::description() const
{
    return QStringLiteral(
        "Add an MCP server and start it. A local server: command + args (+ env); a remote "
        "one: transport \"http\" (or \"sse\") + url (+ headers). scope \"project\" writes the "
        "project's .mcp.json (shared with the repository), \"user\" the user's own file. "
        "Values may use ${VAR} from the environment; never write secrets into the file. The "
        "user approves every addition. Returns when the server runs (with its tools) or "
        "failed.");
}

QJsonObject McpAddServerTool::inputSchema() const
{
    const QJsonObject str{{"type", "string"}};
    const QJsonObject map{{"type", "object"},
                          {"additionalProperties", QJsonObject{{"type", "string"}}}};
    return {
        {"type", "object"},
        {"properties",
         QJsonObject{
             {"name", QJsonObject{{"type", "string"},
                                  {"description", "Short id: letters, digits, - and _."}}},
             {"scope", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"project", "user"}}}},
             {"transport",
              QJsonObject{{"type", "string"}, {"enum", QJsonArray{"stdio", "http", "sse"}}}},
             {"command", str},
             {"args", QJsonObject{{"type", "array"}, {"items", str}}},
             {"env", map},
             {"url", str},
             {"headers", map}}},
        {"required", QJsonArray{"name"}}};
}

QJsonObject McpAddServerTool::entryFor(const QJsonObject &input, QString *error)
{
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_.-]+$"));
    if (!valid.match(input.value("name").toString()).hasMatch()) {
        *error = QObject::tr("name: use letters, digits, - and _.");
        return {};
    }
    const QString transport = input.value("transport")
                                  .toString(input.contains("url") && !input.contains("command")
                                                ? QStringLiteral("http")
                                                : QStringLiteral("stdio"));
    QJsonObject o;
    if (transport == QLatin1String("stdio")) {
        if (input.value("command").toString().trimmed().isEmpty()) {
            *error = QObject::tr("command is required for a local server.");
            return {};
        }
        o.insert("command", input.value("command").toString().trimmed());
        if (!input.value("args").toArray().isEmpty())
            o.insert("args", input.value("args").toArray());
        if (!input.value("env").toObject().isEmpty())
            o.insert("env", input.value("env").toObject());
    } else {
        const QString url = input.value("url").toString().trimmed();
        if (!url.startsWith(QLatin1String("http://")) &&
            !url.startsWith(QLatin1String("https://"))) {
            *error = QObject::tr("url must be http(s) for a remote server.");
            return {};
        }
        o.insert("type", transport == QLatin1String("sse") ? "sse" : "http");
        o.insert("url", url);
        if (!input.value("headers").toObject().isEmpty())
            o.insert("headers", input.value("headers").toObject());
    }
    return o;
}

QString McpAddServerTool::title(const QJsonObject &input) const
{
    return QObject::tr("Add MCP server %1").arg(input.value("name").toString());
}

QString McpAddServerTool::preview(const QJsonObject &input, const ToolContext &ctx) const
{
    Q_UNUSED(ctx);
    QString error;
    const QJsonObject e = entryFor(input, &error);
    const QString where = input.value("scope").toString() == QLatin1String("user")
                              ? QObject::tr("your servers (all projects)")
                              : QObject::tr("this project's .mcp.json");
    return QObject::tr("Add “%1” to %2 and start it:\n%3")
        .arg(input.value("name").toString(), where,
             error.isEmpty() ? QString::fromUtf8(QJsonDocument(e).toJson(QJsonDocument::Indented))
                             : error);
}

ToolJob *McpAddServerTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    if (!m_host)
        return new ImmediateJob(failure(QObject::tr("MCP is not available.")), parent);
    QString error;
    const QJsonObject entry = entryFor(input, &error);
    if (!error.isEmpty())
        return new ImmediateJob(failure(error), parent);
    const QString name = input.value("name").toString();
    const QString scope = input.value("scope").toString() == QLatin1String("user")
                              ? QStringLiteral("user")
                              : QStringLiteral("project");
    const QString r = root(ctx);
    if (!findServer(m_host, r, name).isEmpty())
        return new ImmediateJob(
            failure(
                QObject::tr("A server named “%1” exists. Remove it first, or pick another name.")
                    .arg(name)),
            parent);
    error = writeMcpEntry(m_host->configPath(r, scope), {}, name, entry);
    if (!error.isEmpty())
        return new ImmediateJob(failure(error), parent);
    m_host->ensure(r);
    if (scope == QLatin1String("project"))
        m_host->approve(r, name); // the user approved this call

    // Wait until it runs or fails (a first `npx` download can take a while).
    auto *job = new LaterJob(parent);
    QPointer<McpHost> host = m_host;
    auto check = [job, host, r, name] {
        if (job->done() || !host)
            return;
        const QVariantMap s = findServer(host, r, name);
        const QString state = s.value("state").toString();
        if (state == QLatin1String("ready"))
            job->finish(
                {QObject::tr("Added and running. Its tools: %1. They are available from your "
                             "next step on as mcp__%2__<tool>.")
                     .arg(s.value("tools").toStringList().join(QStringLiteral(", ")), name),
                 false, QObject::tr("running")});
        else if (state == QLatin1String("failed"))
            job->finish(failure(
                QObject::tr("Added, but it does not start: %1").arg(s.value("error").toString())));
    };
    QObject::connect(m_host, &McpHost::changed, job, check);
    QTimer::singleShot(0, job, check);
    QTimer::singleShot(90 * 1000, job, [job] {
        job->finish({QObject::tr("Added; it is still starting. Check with mcp_servers."), false,
                     QObject::tr("starting")});
    });
    return job;
}

// --- mcp_remove_server ------------------------------------------------------------

QString McpRemoveServerTool::description() const
{
    return QStringLiteral(
        "Stop an MCP server and remove it from its config file. The user approves it.");
}

QJsonObject McpRemoveServerTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties", QJsonObject{{"name", QJsonObject{{"type", "string"}}}}},
            {"required", QJsonArray{"name"}}};
}

QString McpRemoveServerTool::title(const QJsonObject &input) const
{
    return QObject::tr("Remove MCP server %1").arg(input.value("name").toString());
}

ToolJob *McpRemoveServerTool::start(const QJsonObject &input, const ToolContext &ctx,
                                    QObject *parent)
{
    if (!m_host)
        return new ImmediateJob(failure(QObject::tr("MCP is not available.")), parent);
    const QString name = input.value("name").toString();
    const QVariantMap s = findServer(m_host, root(ctx), name);
    if (s.isEmpty())
        return new ImmediateJob(failure(QObject::tr("There is no server named “%1”.").arg(name)),
                                parent);
    const QString error =
        removeMcpEntry(m_host->configPath(root(ctx), s.value("scope").toString()), name);
    if (!error.isEmpty())
        return new ImmediateJob(failure(error), parent);
    m_host->ensure(root(ctx));
    return new ImmediateJob({QObject::tr("Removed “%1”.").arg(name), false, QObject::tr("removed")},
                            parent);
}

// --- mcp_resources / mcp_read_resource --------------------------------------------

QString McpResourcesTool::description() const
{
    return QStringLiteral(
        "List the resources MCP servers offer to read (files, records, docs): uri, name, "
        "description. Give server to list one server's; read one with mcp_read_resource.");
}

QJsonObject McpResourcesTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties", QJsonObject{{"server", QJsonObject{{"type", "string"}}}}}};
}

QString McpResourcesTool::title(const QJsonObject &input) const
{
    const QString s = input.value("server").toString();
    return s.isEmpty() ? QObject::tr("MCP resources") : QObject::tr("MCP resources of %1").arg(s);
}

ToolJob *McpResourcesTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    if (!m_host)
        return new ImmediateJob(failure(QObject::tr("MCP is not available.")), parent);
    QList<McpClient *> clients;
    const QString only = input.value("server").toString();
    for (const QVariant &v : m_host->servers(root(ctx))) {
        const QString name = v.toMap().value("name").toString();
        if (!only.isEmpty() && name != only)
            continue;
        if (McpClient *c = m_host->client(root(ctx), name))
            clients << c;
    }
    if (clients.isEmpty())
        return new ImmediateJob(failure(only.isEmpty()
                                            ? QObject::tr("No MCP server is running.")
                                            : QObject::tr("“%1” is not running.").arg(only)),
                                parent);
    auto *job = new LaterJob(parent);
    const QPointer<LaterJob> guard(job); // a cancelled call is deleted before servers answer
    auto lines = std::make_shared<QStringList>();
    auto left = std::make_shared<int>(int(clients.size()));
    for (McpClient *c : clients) {
        const QString server = c->config().name;
        c->request(
            QStringLiteral("resources/list"), {},
            [guard, lines, left, server](const QJsonObject &result, const QString &error) {
                if (!error.isEmpty()) {
                    *lines << QStringLiteral("%1: %2").arg(server, error);
                } else {
                    const QJsonArray list = result.value("resources").toArray();
                    if (list.isEmpty())
                        *lines << QObject::tr("%1: no resources").arg(server);
                    for (const auto &r : list) {
                        const QJsonObject o = r.toObject();
                        *lines << QStringLiteral("%1: %2 – %3%4")
                                      .arg(server, o.value("uri").toString(),
                                           o.value("name").toString(),
                                           o.value("description").toString().isEmpty()
                                               ? QString()
                                               : QStringLiteral(" (") +
                                                     o.value("description").toString().left(200) +
                                                     QLatin1Char(')'));
                    }
                }
                if (--*left == 0 && guard)
                    guard->finish({lines->join(QLatin1Char('\n')), false, QString()});
            });
    }
    return job;
}

QString McpReadResourceTool::description() const
{
    return QStringLiteral("Read a resource of an MCP server by its uri (from mcp_resources).");
}

QJsonObject McpReadResourceTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties", QJsonObject{{"server", QJsonObject{{"type", "string"}}},
                                       {"uri", QJsonObject{{"type", "string"}}}}},
            {"required", QJsonArray{"server", "uri"}}};
}

QString McpReadResourceTool::title(const QJsonObject &input) const
{
    return input.value("server").toString() + QStringLiteral(" · ") + input.value("uri").toString();
}

ToolJob *McpReadResourceTool::start(const QJsonObject &input, const ToolContext &ctx,
                                    QObject *parent)
{
    McpClient *c = m_host ? m_host->client(root(ctx), input.value("server").toString()) : nullptr;
    if (!c)
        return new ImmediateJob(
            failure(QObject::tr("“%1” is not running.").arg(input.value("server").toString())),
            parent);
    auto *job = new LaterJob(parent);
    const QPointer<LaterJob> guard(job);
    c->request(QStringLiteral("resources/read"), {{"uri", input.value("uri").toString()}},
               [guard](const QJsonObject &result, const QString &error) {
                   if (guard)
                       guard->finish(error.isEmpty()
                                         ? ToolResult{resourceText(result), false, QString()}
                                         : failure(error));
               });
    return job;
}

} // namespace skyrix
