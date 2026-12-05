#include "lsp/LspHost.h"

#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>

namespace skyrix {

LspHost::LspHost(QString userConfig, QObject *parent)
    : QObject(parent), m_userConfig(std::move(userConfig))
{
}

LspHost::~LspHost()
{
    qDeleteAll(m_clients); // kills the processes
}

LspClient *LspHost::client(const QString &rootIn, const QString &path, QString *why)
{
    const QString root = QDir::cleanPath(rootIn);
    const QList<LspServerConfig> all = lspServers(m_userConfig);
    const LspServerConfig *cfg = lspServerFor(all, path);
    if (!cfg) {
        if (why)
            *why = tr("No language server is set up for .%1 files. Add one in %2.")
                       .arg(QFileInfo(path).suffix(), QDir::toNativeSeparators(m_userConfig));
        return nullptr;
    }
    const QString k = LspClient::key(root) + QLatin1Char('|') + cfg->name;
    LspClient *c = m_clients.value(k);
    // A server that failed (not installed, crashed) is tried again on the next question.
    if (c && (c->state() == LspClient::State::Failed || c->state() == LspClient::State::Stopped)) {
        m_clients.remove(k);
        c->deleteLater();
        c = nullptr;
    }
    if (!c) {
        c = new LspClient(*cfg, root, this);
        connect(c, &LspClient::stateChanged, this, &LspHost::changed);
        m_clients.insert(k, c);
        c->start();
    }
    return c;
}

LspClient *LspHost::running(const QString &rootIn, const QString &path) const
{
    const QList<LspServerConfig> all = lspServers(m_userConfig);
    const LspServerConfig *cfg = lspServerFor(all, path);
    if (!cfg)
        return nullptr;
    LspClient *c =
        m_clients.value(LspClient::key(QDir::cleanPath(rootIn)) + QLatin1Char('|') + cfg->name);
    return c && c->state() == LspClient::State::Ready ? c : nullptr;
}

void LspHost::diagnostics(LspClient *client, const QString &path, int timeoutMs,
                          std::function<void(const QList<LspDiagnostic> &, bool)> done)
{
    if (!client->sync(path)) {
        done({}, false);
        return;
    }
    // A server that is asked (LSP 3.17 pull) answers right away; once it is ready.
    QPointer<LspClient> pc(client);
    auto pull = [pc, path, done] {
        if (!pc)
            return done({}, false);
        pc->pullDiagnostics(path, [pc, path, done] {
            bool fresh = false;
            const QList<LspDiagnostic> list =
                pc ? pc->diagnostics(path, &fresh) : QList<LspDiagnostic>();
            done(list, fresh);
        });
    };
    if (client->state() == LspClient::State::Ready && client->pulls())
        return pull();
    bool fresh = false;
    const QList<LspDiagnostic> now = client->diagnostics(path, &fresh);
    if (fresh) {
        done(now, true);
        return;
    }
    // Wait for the server's next publish of this file (or the timeout).
    auto finished = std::make_shared<bool>(false);
    auto *ctx = new QObject(this);
    const QString key = LspClient::key(path);
    QPointer<LspClient> c(client);
    auto finish = [finished, ctx, c, path, done] {
        if (*finished)
            return;
        *finished = true;
        ctx->deleteLater();
        bool fresh = false;
        const QList<LspDiagnostic> list = c ? c->diagnostics(path, &fresh) : QList<LspDiagnostic>();
        done(list, fresh);
    };
    connect(client, &LspClient::diagnosticsChanged, ctx, [key, finish](const QString &p) {
        if (LspClient::key(p) == key)
            finish();
    });
    connect(client, &LspClient::stateChanged, ctx, [c, finish, path] {
        if (c && c->state() == LspClient::State::Ready && c->pulls()) {
            // Just started and it is asked, not told: ask, the answer ends the wait.
            c->pullDiagnostics(path, finish);
            return;
        }
        if (!c ||
            (c->state() != LspClient::State::Starting && c->state() != LspClient::State::Ready))
            finish();
    });
    QTimer::singleShot(timeoutMs, ctx, finish);
}

void LspHost::stopAll()
{
    for (LspClient *c : std::as_const(m_clients))
        c->stop();
}

QVariantList LspHost::servers(const QString &rootIn) const
{
    QVariantList out;
    const QString prefix = LspClient::key(QDir::cleanPath(rootIn)) + QLatin1Char('|');
    for (auto it = m_clients.cbegin(); it != m_clients.cend(); ++it) {
        if (!it.key().startsWith(prefix))
            continue;
        const LspClient *c = it.value();
        const char *state = c->state() == LspClient::State::Ready      ? "ready"
                            : c->state() == LspClient::State::Starting ? "starting"
                            : c->state() == LspClient::State::Failed   ? "failed"
                                                                       : "stopped";
        out.append(QVariantMap{{"name", c->config().name},
                               {"command", c->config().command},
                               {"state", QString::fromLatin1(state)},
                               {"error", c->error()}});
    }
    return out;
}

} // namespace skyrix
