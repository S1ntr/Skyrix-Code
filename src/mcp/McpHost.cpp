#include "mcp/McpHost.h"

#include "mcp/McpOAuth.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QThreadPool>
#include <QTimer>

#include "core/Attachments.h"

namespace skyrix {

namespace {

QString sanitize(const QString &s)
{
    static const QRegularExpression bad(QStringLiteral("[^A-Za-z0-9_-]"));
    QString out = s;
    out.replace(bad, QStringLiteral("_"));
    return out;
}

QString cleanRoot(const QString &root) { return root.isEmpty() ? root : QDir::cleanPath(root); }

constexpr int kCallTimeoutMs = 10 * 60 * 1000;
constexpr qsizetype kMaxResult = 100000;

// A tools/call in flight; cancelling tells the server. Pictures in the result are
// stored (off the UI thread) before it finishes.
class McpCallJob : public ToolJob {
public:
    McpCallJob(McpClient *client, const QString &tool, const QJsonObject &args,
               const QString &imageDir, QObject *parent)
        : ToolJob(parent), m_client(client)
    {
        QPointer<McpCallJob> self(this);
        m_id = client->request(
            QStringLiteral("tools/call"), {{"name", tool}, {"arguments", args}},
            [self, imageDir](const QJsonObject &result, const QString &error) {
                if (!self)
                    return;
                self->m_done = true;
                if (!error.isEmpty()) {
                    emit self->finished({error, true, QObject::tr("error")});
                    return;
                }
                QList<McpImage> images;
                ToolResult r = mcpToolResult(result, imageDir.isEmpty() ? nullptr : &images);
                if (images.isEmpty()) {
                    emit self->finished(r);
                    return;
                }
                QThreadPool::globalInstance()->start([self, r, images, imageDir]() mutable {
                    int failed = 0;
                    r.images = storeMcpImages(images, imageDir, &failed);
                    if (failed > 0)
                        r.content += QStringLiteral("\n\n") +
                                     QObject::tr("[%n picture(s) could not be read]", "", failed);
                    QMetaObject::invokeMethod(
                        QCoreApplication::instance(),
                        [self, r] {
                            if (self && !self->m_cancelled)
                                emit self->finished(r);
                        },
                        Qt::QueuedConnection);
                });
            },
            kCallTimeoutMs);
    }
    void cancel() override
    {
        if (!m_done && m_client)
            m_client->cancel(m_id);
        m_done = true;
        m_cancelled = true; // pictures still being stored are dropped
    }

private:
    QPointer<McpClient> m_client;
    qint64 m_id = 0;
    bool m_done = false;
    bool m_cancelled = false;
};

} // namespace

QString mcpToolName(const QString &server, const QString &tool)
{
    QString full =
        QStringLiteral("mcp__") + sanitize(server) + QStringLiteral("__") + sanitize(tool);
    if (full.size() <= 64)
        return full;
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(full.toUtf8(), QCryptographicHash::Sha1).toHex().left(6));
    return full.left(57) + QLatin1Char('_') + hash;
}

QString mcpCallTitle(const QString &toolName)
{
    if (!toolName.startsWith(QLatin1String("mcp__")))
        return toolName;
    QString rest = toolName.mid(5);
    const qsizetype sep = rest.indexOf(QLatin1String("__"));
    if (sep < 0)
        return rest;
    return rest.left(sep) + QStringLiteral(" · ") + rest.mid(sep + 2);
}

ToolResult mcpToolResult(const QJsonObject &result, QList<McpImage> *images)
{
    // A raster picture the model can take: kept for `images` (up to the limit).
    auto takePicture = [images](const QString &mediaType, const QString &base64) {
        static const QStringList kinds{"image/png", "image/jpeg", "image/gif", "image/webp"};
        if (!images || images->size() >= kMaxMcpImages || !kinds.contains(mediaType.toLower()) ||
            base64.isEmpty())
            return false;
        images->append({mediaType.toLower(), QByteArray::fromBase64(base64.toLatin1())});
        return true;
    };
    QStringList parts;
    for (const auto &v : result.value("content").toArray()) {
        const QJsonObject c = v.toObject();
        const QString type = c.value("type").toString();
        if (type == QLatin1String("text")) {
            parts << c.value("text").toString();
        } else if (type == QLatin1String("image") &&
                   takePicture(c.value("mimeType").toString(), c.value("data").toString())) {
            parts << QObject::tr("[Picture %1 (%2), attached]")
                         .arg(images->size())
                         .arg(c.value("mimeType").toString());
        } else if (type == QLatin1String("resource") &&
                   c.value("resource").toObject().contains("blob") &&
                   takePicture(c.value("resource").toObject().value("mimeType").toString(),
                               c.value("resource").toObject().value("blob").toString())) {
            parts << QObject::tr("[Picture %1 (%2), attached]")
                         .arg(images->size())
                         .arg(c.value("resource").toObject().value("uri").toString());
        } else if (type == QLatin1String("image") || type == QLatin1String("audio")) {
            const qint64 bytes = c.value("data").toString().size() * 3 / 4;
            parts << QObject::tr("[%1 %2, %3 KB – not shown to the model]")
                         .arg(type, c.value("mimeType").toString())
                         .arg(qMax<qint64>(1, bytes / 1024));
        } else if (type == QLatin1String("resource_link")) {
            parts << QStringLiteral("[%1](%2)")
                         .arg(c.value("name").toString(c.value("uri").toString()),
                              c.value("uri").toString());
        } else if (type == QLatin1String("resource")) {
            const QJsonObject r = c.value("resource").toObject();
            if (r.contains("text"))
                parts << r.value("text").toString();
            else
                parts << QObject::tr("[resource %1 (%2)]")
                             .arg(r.value("uri").toString(), r.value("mimeType").toString());
        }
    }
    if (parts.isEmpty() && result.value("structuredContent").isObject())
        parts << QString::fromUtf8(QJsonDocument(result.value("structuredContent").toObject())
                                       .toJson(QJsonDocument::Indented));
    ToolResult r;
    r.content = parts.join(QStringLiteral("\n\n"));
    if (r.content.size() > kMaxResult)
        r.content =
            r.content.left(kMaxResult) + QObject::tr("\n\n[Output truncated: %1 more characters]")
                                             .arg(r.content.size() - kMaxResult);
    r.isError = result.value("isError").toBool();
    if (r.content.isEmpty())
        r.content = r.isError ? QObject::tr("The tool failed without a message.")
                              : QObject::tr("(no output)");
    r.meta = r.isError ? QObject::tr("error") : QObject::tr("done");
    return r;
}

QJsonArray storeMcpImages(const QList<McpImage> &images, const QString &storeDir, int *failed)
{
    QJsonArray out;
    int bad = 0;
    for (const McpImage &img : images) {
        const QImage decoded = QImage::fromData(img.data);
        const QString ext = img.mediaType.section(QLatin1Char('/'), 1);
        const Attachment a = prepareImage(decoded, QStringLiteral("tool-image.") + ext, storeDir);
        if (a.error.isEmpty())
            out.append(toolImageBlock(a));
        else
            ++bad;
    }
    if (failed)
        *failed = bad;
    return out;
}

// --- McpTool -------------------------------------------------------------------------

McpTool::McpTool(McpClient *client, McpToolDef def, QString exposedName)
    : m_client(client), m_def(std::move(def)), m_name(std::move(exposedName))
{
}

QString McpTool::serverName() const { return m_client ? m_client->config().name : QString(); }

QString McpTool::description() const
{
    QString d = m_def.description.trimmed();
    if (d.isEmpty())
        d = QObject::tr("Tool \"%1\" of the MCP server \"%2\".").arg(m_def.name, serverName());
    return d.left(4000);
}

QJsonObject McpTool::inputSchema() const
{
    QJsonObject s = m_def.inputSchema;
    s.remove(QStringLiteral("$schema"));
    if (s.value("type").toString() != QLatin1String("object"))
        s.insert("type", QStringLiteral("object"));
    if (!s.contains("properties"))
        s.insert("properties", QJsonObject());
    return s;
}

QString McpTool::title(const QJsonObject &input) const
{
    Q_UNUSED(input);
    return serverName() + QStringLiteral(" · ") +
           (m_def.title.isEmpty() ? m_def.name : m_def.title);
}

QString McpTool::preview(const QJsonObject &input, const ToolContext &ctx) const
{
    Q_UNUSED(ctx);
    QString args = QString::fromUtf8(QJsonDocument(input).toJson(QJsonDocument::Indented));
    if (args.size() > 4000)
        args = args.left(4000) + QStringLiteral("…");
    return title(input) + QStringLiteral("\n") + args;
}

ToolJob *McpTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    Q_UNUSED(ctx);
    if (!m_client || m_client->state() != McpClient::State::Ready)
        return new ImmediateJob(
            {QObject::tr("The MCP server \"%1\" is not running.").arg(serverName()), true,
             QObject::tr("error")},
            parent);
    return new McpCallJob(m_client, m_def.name, input, m_imageDir, parent);
}

// --- McpHost -------------------------------------------------------------------------

McpHost::McpHost(QNetworkAccessManager *nam, QString userConfigPath, GetSetting get, SetSetting set,
                 QObject *parent)
    : QObject(parent), m_nam(nam), m_userConfig(std::move(userConfigPath)), m_get(std::move(get)),
      m_set(std::move(set))
{
}

McpHost::~McpHost() { stopAll(); }

void McpHost::stopAll()
{
    // Destroying the clients ends their servers now (no event loop may be left to run
    // deferred deletes at exit).
    for (const auto &p : std::as_const(m_projects))
        for (const auto &s : p->servers)
            if (s->client)
                s->client->disconnect(this);
    m_projects.clear();
}

QString McpHost::decision(const QString &root, const McpServerConfig &c) const
{
    if (!m_get)
        return {};
    const QJsonObject all =
        QJsonDocument::fromJson(m_get(QStringLiteral("mcp.approvals")).toUtf8()).object();
    const QJsonObject e = all.value(root).toObject().value(c.name).toObject();
    if (e.value("fingerprint").toString() != c.fingerprint())
        return {}; // the entry changed since: ask again
    return e.value("decision").toString();
}

void McpHost::remember(const QString &root, const McpServerConfig &c, const QString &decision)
{
    if (!m_get || !m_set)
        return;
    QJsonObject all =
        QJsonDocument::fromJson(m_get(QStringLiteral("mcp.approvals")).toUtf8()).object();
    QJsonObject project = all.value(root).toObject();
    project.insert(c.name, QJsonObject{{"fingerprint", c.fingerprint()}, {"decision", decision}});
    all.insert(root, project);
    m_set(QStringLiteral("mcp.approvals"),
          QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)));
}

bool McpHost::trusted(const QString &root, const McpServerConfig &c) const
{
    return c.scope != QLatin1String("project") || decision(root, c) == QLatin1String("allow");
}

void McpHost::ensure(const QString &rootIn)
{
    const QString root = cleanRoot(rootIn);
    if (root.isEmpty())
        return;
    std::shared_ptr<Project> &p = m_projects[root];
    if (!p)
        p = std::make_shared<Project>();
    QStringList errors;
    QList<McpServerConfig> configs = loadMcpServers(root, m_userConfig, &errors);
    if (!m_demoProject.isEmpty())
        if (QFile f(m_demoProject); f.open(QIODevice::ReadOnly))
            configs += parseMcpConfig(f.readAll(), QStringLiteral("project"), {});
    bool changedAny = errors != p->errors;
    p->errors = errors;

    std::vector<std::unique_ptr<Server>> next;
    for (const McpServerConfig &c : configs) {
        std::unique_ptr<Server> s;
        for (auto &old : p->servers)
            if (old && old->config.name == c.name && old->config.scope == c.scope &&
                old->config.fingerprint() == c.fingerprint() && old->config.error == c.error &&
                old->config.disabled == c.disabled)
                s = std::move(old);
        if (!s) {
            s = std::make_unique<Server>();
            s->config = c;
            changedAny = true;
        }
        s->denied =
            c.scope == QLatin1String("project") && decision(root, c) == QLatin1String("deny");
        if (!s->denied && !c.disabled && trusted(root, c) &&
            (!s->client || s->client->state() == McpClient::State::Stopped))
            startServer(root, *s);
        next.push_back(std::move(s));
    }
    for (auto &old : p->servers)
        if (old) { // removed or changed: stopped
            changedAny = true;
            if (old->client) {
                old->client->disconnect(this);
                old->client->stop();
            }
        }
    p->servers = std::move(next);
    if (changedAny)
        emit changed(root);
}

bool McpHost::usesOAuth(const McpServerConfig &c) const
{
    if (!m_oauth || c.transport == McpServerConfig::Transport::Stdio)
        return false;
    // A configured Authorization header is the user's own way in.
    for (auto it = c.headers.begin(); it != c.headers.end(); ++it)
        if (it.key().compare(QLatin1String("Authorization"), Qt::CaseInsensitive) == 0)
            return false;
    return true;
}

void McpHost::startServer(const QString &root, Server &s)
{
    if (!s.client) {
        s.client = std::make_unique<McpClient>(s.config, root, m_nam);
        McpClient *client = s.client.get();
        Server *sp = &s;
        if (usesOAuth(s.config))
            client->setTokenProvider([oauth = QPointer<McpOAuth>(m_oauth), url = s.config.url] {
                return oauth ? oauth->accessToken(url) : QString();
            });
        connect(client, &McpClient::stateChanged, this, [this, root, sp, client] {
            if (client->state() == McpClient::State::Ready) {
                sp->restarts = 0;
                sp->refreshTried = false;
                sp->authError.clear();
            } else if (client->state() == McpClient::State::Failed && client->authRequired()) {
                // Expired token: refresh once and connect again; otherwise wait for a sign-in.
                if (usesOAuth(sp->config) && client->authStatus() == 401 && !sp->refreshTried &&
                    m_oauth->canRefresh(sp->config.url)) {
                    sp->refreshTried = true;
                    QPointer<McpClient> c(client);
                    m_oauth->refresh(sp->config.url, [c](bool ok, const QString &) {
                        if (ok && c && c->state() == McpClient::State::Failed)
                            c->start();
                    });
                }
            } else if (client->state() == McpClient::State::Failed && !sp->tools.empty() &&
                       sp->restarts < 3) {
                // It worked before and crashed: start it again, waiting longer each time.
                static constexpr int delays[] = {2000, 8000, 30000};
                const int delay = delays[sp->restarts];
                ++sp->restarts;
                QPointer<McpClient> c(client);
                QTimer::singleShot(delay, client, [c] {
                    if (c && c->state() == McpClient::State::Failed)
                        c->start();
                });
            }
            emit changed(root);
        });
        connect(client, &McpClient::toolsChanged, this, [this, root, sp] {
            rebuildTools(*sp);
            emit changed(root);
        });
        connect(client, &McpClient::promptsChanged, this, [this, root] { emit changed(root); });
    }
    // A token about to expire is refreshed before connecting, not after a failed request.
    if (usesOAuth(s.config) && m_oauth->canRefresh(s.config.url)) {
        const auto t = m_oauth->tokens(s.config.url);
        if (t && t->expired()) {
            QPointer<McpClient> c(s.client.get());
            m_oauth->refresh(s.config.url, [c](bool, const QString &) {
                if (c && c->state() != McpClient::State::Ready &&
                    c->state() != McpClient::State::Starting)
                    c->start(); // without a fresh token it asks for a sign-in
            });
            return;
        }
    }
    s.client->start();
}

void McpHost::rebuildTools(Server &s)
{
    s.tools.clear();
    if (!s.client)
        return;
    QSet<QString> names;
    for (const McpToolDef &d : s.client->tools()) {
        const QString name = mcpToolName(s.config.name, d.name);
        if (names.contains(name))
            continue;
        names.insert(name);
        s.tools.push_back(std::make_unique<McpTool>(s.client.get(), d, name));
        s.tools.back()->setImageDir(m_imageDir);
    }
}

McpHost::Server *McpHost::server(const QString &root, const QString &name) const
{
    const auto p = m_projects.value(cleanRoot(root));
    if (!p)
        return nullptr;
    for (const auto &s : p->servers)
        if (s->config.name == name)
            return s.get();
    return nullptr;
}

QList<ToolSpec> McpHost::specs(const QString &root) const
{
    QList<ToolSpec> out;
    const auto p = m_projects.value(cleanRoot(root));
    if (!p)
        return out;
    for (const auto &s : p->servers)
        if (s->client && s->client->state() == McpClient::State::Ready)
            for (const auto &t : s->tools)
                out << t->spec();
    return out;
}

ITool *McpHost::find(const QString &root, const QString &name) const
{
    const auto p = m_projects.value(cleanRoot(root));
    if (!p || !name.startsWith(QLatin1String("mcp__")))
        return nullptr;
    for (const auto &s : p->servers)
        for (const auto &t : s->tools)
            if (t->name() == name)
                return t.get();
    return nullptr;
}

McpClient *McpHost::client(const QString &root, const QString &name) const
{
    const Server *s = server(root, name);
    return s && s->client && s->client->state() == McpClient::State::Ready ? s->client.get()
                                                                           : nullptr;
}

QString McpHost::instructions(const QString &root) const
{
    QStringList out;
    const auto p = m_projects.value(cleanRoot(root));
    if (!p)
        return {};
    for (const auto &s : p->servers)
        if (s->client && s->client->state() == McpClient::State::Ready &&
            !s->client->instructions().trimmed().isEmpty())
            out << QStringLiteral("## %1\n%2")
                       .arg(s->config.name, s->client->instructions().trimmed().left(4000));
    return out.join(QStringLiteral("\n\n"));
}

QVariantList McpHost::servers(const QString &root) const
{
    QVariantList out;
    const auto p = m_projects.value(cleanRoot(root));
    if (!p)
        return out;
    for (const auto &s : p->servers) {
        QString state = QStringLiteral("pending");
        QString error = s->config.error;
        if (s->config.disabled)
            state = QStringLiteral("disabled");
        else if (s->denied)
            state = QStringLiteral("denied");
        else if (s->client) {
            switch (s->client->state()) {
            case McpClient::State::Starting:
                state = QStringLiteral("starting");
                break;
            case McpClient::State::Ready:
                state = QStringLiteral("ready");
                break;
            case McpClient::State::Failed:
                state = s->client->authRequired() && usesOAuth(s->config)
                            ? QStringLiteral("auth")
                            : QStringLiteral("failed");
                error = s->client->error();
                break;
            case McpClient::State::Stopped:
                state = QStringLiteral("stopped");
                break;
            }
        } else if (!s->config.error.isEmpty()) {
            state = QStringLiteral("failed");
        }
        const bool oauth = usesOAuth(s->config);
        if (oauth && m_oauth->signingIn(s->config.url))
            state = QStringLiteral("authorizing");
        if (state == QLatin1String("auth"))
            error = s->authError; // only a failed sign-in is an error here
        QStringList tools;
        for (const auto &t : s->tools)
            tools << t->name().mid(t->name().lastIndexOf(QLatin1String("__")) + 2);
        const char *transport = s->config.transport == McpServerConfig::Transport::Stdio  ? "stdio"
                                : s->config.transport == McpServerConfig::Transport::Http ? "http"
                                                                                          : "sse";
        out.append(QVariantMap{
            {"name", s->config.name},
            {"scope", s->config.scope},
            {"transport", QString::fromLatin1(transport)},
            {"summary", s->config.summary()},
            {"state", state},
            {"error", error},
            {"tools", tools},
            {"toolCount", int(s->tools.size())},
            {"oauth", oauth},
            {"signedIn", oauth && m_oauth->signedIn(s->config.url)},
            {"authUrl", oauth ? m_oauth->pendingUrl(s->config.url).toString() : QString()}});
    }
    return out;
}

QString McpHost::configPath(const QString &root, const QString &scope) const
{
    if (scope == QLatin1String("project")) {
        if (!m_demoProject.isEmpty())
            return m_demoProject; // demo runs never write into a real project
        return root.isEmpty() ? QString() : QDir(cleanRoot(root)).filePath(".mcp.json");
    }
    return m_userConfig;
}

QStringList McpHost::configErrors(const QString &root) const
{
    const auto p = m_projects.value(cleanRoot(root));
    return p ? p->errors : QStringList();
}

int McpHost::pendingApprovals(const QString &root) const
{
    int n = 0;
    const auto p = m_projects.value(cleanRoot(root));
    if (p)
        for (const auto &s : p->servers)
            n += !s->client && !s->denied && !s->config.disabled && s->config.error.isEmpty() ? 1
                                                                                              : 0;
    return n;
}

void McpHost::approve(const QString &root, const QString &name)
{
    if (Server *s = server(root, name)) {
        remember(cleanRoot(root), s->config, QStringLiteral("allow"));
        s->denied = false;
        if (!s->config.disabled)
            startServer(cleanRoot(root), *s);
        emit changed(cleanRoot(root));
    }
}

void McpHost::deny(const QString &root, const QString &name)
{
    if (Server *s = server(root, name)) {
        remember(cleanRoot(root), s->config, QStringLiteral("deny"));
        s->denied = true;
        if (s->client) {
            s->client->disconnect(this);
            s->client->stop();
            s->client.reset();
        }
        s->tools.clear();
        emit changed(cleanRoot(root));
    }
}

void McpHost::signIn(const QString &root, const QString &name)
{
    Server *s = server(root, name);
    if (!s || !usesOAuth(s->config) || s->denied || s->config.disabled)
        return;
    const QString r = cleanRoot(root);
    s->authError.clear();
    const QByteArray challenge = s->client ? s->client->authChallenge() : QByteArray();
    QPointer<McpHost> self(this);
    m_oauth->signIn(s->config.url, challenge, s->config.oauth,
                    [self, r, name](bool ok, const QString &error) {
                        if (!self)
                            return;
                        Server *sv = self->server(r, name);
                        if (!sv)
                            return;
                        if (ok) {
                            sv->refreshTried = false;
                            self->restart(r, name);
                        } else {
                            sv->authError = error;
                            emit self->changed(r);
                        }
                    });
    emit changed(r); // "authorizing"
}

void McpHost::cancelSignIn(const QString &root, const QString &name)
{
    if (Server *s = server(root, name); s && m_oauth)
        m_oauth->cancel(s->config.url);
}

void McpHost::signOut(const QString &root, const QString &name)
{
    Server *s = server(root, name);
    if (!s || !usesOAuth(s->config))
        return;
    m_oauth->forget(s->config.url);
    restart(root, name);
}

void McpHost::restart(const QString &root, const QString &name)
{
    if (Server *s = server(root, name)) {
        if (s->client)
            s->client->stop();
        s->restarts = 0;
        if (!s->denied && !s->config.disabled && trusted(cleanRoot(root), s->config))
            startServer(cleanRoot(root), *s);
        emit changed(cleanRoot(root));
    }
}

} // namespace skyrix
