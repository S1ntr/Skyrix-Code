#include "lsp/LspClient.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>

namespace skyrix {

namespace {
constexpr qsizetype kMaxMessage = 64 * 1024 * 1024;
constexpr qint64 kMaxFile = 4 * 1024 * 1024; // larger files are not sent to a server
} // namespace

LspClient::LspClient(LspServerConfig config, QString root, QObject *parent)
    : QObject(parent), m_config(std::move(config)), m_root(QDir::cleanPath(std::move(root)))
{
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &LspClient::onReadyRead);
    connect(&m_process, &QProcess::readyReadStandardError, this,
            [this] { m_process.readAllStandardError(); }); // logs; never let the pipe fill up
    connect(&m_process, &QProcess::finished, this, [this](int code) {
        if (m_state == State::Stopped)
            return;
        const QString why = tr("The language server stopped (exit code %1).").arg(code);
        setState(State::Failed, why);
        failAll(why);
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || m_state == State::Stopped)
            return;
        const QString why = tr("%1 could not be started.").arg(m_config.command);
        setState(State::Failed, why);
        failAll(why);
    });
}

LspClient::~LspClient()
{
    m_process.disconnect(this);
    if (m_process.state() != QProcess::NotRunning) {
        m_tree.kill();
        m_process.waitForFinished(1000);
    }
    for (const Pending &p : std::as_const(m_pending))
        delete p.timer;
}

QString LspClient::uriFor(const QString &path)
{
    return QUrl::fromLocalFile(QDir::cleanPath(path)).toString(QUrl::FullyEncoded);
}

QString LspClient::pathFor(const QString &uri)
{
    // Servers write "file:///c%3A/x" (an encoded drive colon) as well as "file:///C:/x".
    return QDir::cleanPath(QUrl(uri).toLocalFile());
}

QString LspClient::key(const QString &path)
{
#ifdef Q_OS_WIN
    return QDir::cleanPath(path).toLower();
#else
    return QDir::cleanPath(path);
#endif
}

void LspClient::setState(State s, const QString &error)
{
    m_state = s;
    m_error = error;
    emit stateChanged();
}

void LspClient::failAll(const QString &error)
{
    const auto pending = std::exchange(m_pending, {});
    for (const Pending &p : pending) {
        p.timer->deleteLater();
        if (p.done)
            p.done({}, error);
    }
    m_waiting.clear();
}

void LspClient::start()
{
    if (m_state == State::Starting || m_state == State::Ready)
        return;
    setState(State::Starting);
    // Finding a program in a long PATH takes a while on Windows: off the UI thread.
    const QString cmd = m_config.command;
    const QString root = m_root;
    const bool typescript =
        m_config.name == QLatin1String("typescript") && m_config.source == QLatin1String("builtin");
    QPointer<LspClient> self(this);
    QThreadPool::globalInstance()->start([self, cmd, root, typescript] {
        QString program = cmd;
        QStringList args; // empty = the configured ones
        if (QFileInfo(cmd).isRelative() && !cmd.contains(QLatin1Char('/')) &&
            !cmd.contains(QLatin1Char('\\')))
            program = QStandardPaths::findExecutable(cmd);
        else if (QFileInfo(cmd).isRelative())
            program = QDir(root).absoluteFilePath(cmd);
        if (typescript) {
            // TypeScript 7 is its own language server (`tsc --lsp --stdio`); older versions go
            // through typescript-language-server. The project's TypeScript decides, else the
            // one installed globally.
            const auto major = [](const QString &packageDir) {
                QFile f(packageDir + QStringLiteral("/package.json"));
                if (!f.open(QIODevice::ReadOnly))
                    return 0;
                return QJsonDocument::fromJson(f.readAll())
                    .object()
                    .value("version")
                    .toString()
                    .section(QLatin1Char('.'), 0, 0)
                    .toInt();
            };
            QString tsc;
            const QString local = root + QStringLiteral("/node_modules/typescript");
            if (QFileInfo::exists(local)) {
                if (major(local) >= 7)
                    tsc = QStandardPaths::findExecutable(
                        QStringLiteral("tsc"), {root + QStringLiteral("/node_modules/.bin")});
            } else if (const QString global = QStandardPaths::findExecutable(QStringLiteral("tsc"));
                       !global.isEmpty()) {
                const QDir bin = QFileInfo(global).absoluteDir();
                for (const QString &rel : {QStringLiteral("node_modules/typescript"),
                                           QStringLiteral("../lib/node_modules/typescript")})
                    if (major(QDir::cleanPath(bin.filePath(rel))) >= 7)
                        tsc = global;
            }
            if (!tsc.isEmpty()) {
                program = tsc;
                args = {QStringLiteral("--lsp"), QStringLiteral("--stdio")};
            }
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, program, args] {
                if (self)
                    self->launch(program, args);
            },
            Qt::QueuedConnection);
    });
}

void LspClient::launch(const QString &program, const QStringList &args)
{
    if (m_state != State::Starting)
        return;
    if (program.isEmpty() || !QFileInfo::exists(program)) {
        QString why = tr("%1 is not installed.").arg(m_config.command);
        if (!m_config.installHint.isEmpty())
            why += QLatin1Char(' ') + tr("Install it with: %1").arg(m_config.installHint);
        setState(State::Failed, why);
        failAll(why);
        return;
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (auto it = m_config.env.begin(); it != m_config.env.end(); ++it)
        env.insert(it.key(), it.value());
    m_process.setProcessEnvironment(env);
    m_process.setWorkingDirectory(m_root);
    m_tree.attach(m_process);
    m_process.start(program, args.isEmpty() ? m_config.args : args);

    // typescript-language-server needs TypeScript itself: the project's, else the copy
    // installed globally next to the server (npm install -g typescript).
    QJsonObject init = m_config.initializationOptions;
    if (m_config.name == QLatin1String("typescript") && args.isEmpty() &&
        !init.contains("tsserver") &&
        !QFileInfo::exists(m_root + QStringLiteral("/node_modules/typescript/lib/tsserver.js"))) {
        const QDir bin = QFileInfo(program).absoluteDir();
        for (const QString &rel :
             {QStringLiteral("node_modules/typescript/lib/tsserver.js"),
              QStringLiteral("../lib/node_modules/typescript/lib/tsserver.js")})
            if (const QString p = QDir::cleanPath(bin.filePath(rel)); QFileInfo::exists(p)) {
                init.insert("tsserver", QJsonObject{{"path", QDir::toNativeSeparators(p)}});
                break;
            }
    }
    const QString rootUri = uriFor(m_root);
    const QJsonObject caps{
        {"textDocument",
         QJsonObject{
             {"synchronization", QJsonObject{{"didSave", false}, {"dynamicRegistration", false}}},
             {"publishDiagnostics",
              QJsonObject{{"relatedInformation", false}, {"versionSupport", true}}},
             {"definition", QJsonObject{{"linkSupport", true}}},
             {"references", QJsonObject{}},
             {"rename", QJsonObject{{"prepareSupport", false}}},
             {"hover", QJsonObject{{"contentFormat", QJsonArray{"markdown", "plaintext"}}}},
             {"documentSymbol", QJsonObject{{"hierarchicalDocumentSymbolSupport", true}}}}},
        {"workspace", QJsonObject{{"configuration", true},
                                  {"workspaceFolders", true},
                                  {"workspaceEdit", QJsonObject{{"documentChanges", true}}}}},
        {"window", QJsonObject{{"workDoneProgress", false}}},
        {"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}}};
    QJsonObject params{
        {"processId", int(QCoreApplication::applicationPid())},
        {"clientInfo", QJsonObject{{"name", "Skyrix Code"}}},
        {"rootUri", rootUri},
        {"rootPath", QDir::toNativeSeparators(m_root)},
        {"workspaceFolders",
         QJsonArray{QJsonObject{{"uri", rootUri}, {"name", QFileInfo(m_root).fileName()}}}},
        {"capabilities", caps}};
    if (!init.isEmpty())
        params.insert("initializationOptions", init);
    const qint64 id = m_nextId++;
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, id] {
        if (!m_pending.contains(id))
            return;
        m_pending.take(id).timer->deleteLater();
        const QString why = tr("The language server did not start in time.");
        setState(State::Failed, why);
        failAll(why);
        m_tree.kill();
    });
    timer->start(60000);
    m_pending.insert(
        id,
        {[this](const QJsonValue &result, const QString &error) {
             if (!error.isEmpty()) {
                 setState(State::Failed, error);
                 failAll(error);
                 return;
             }
             // Servers that answer textDocument/diagnostic (LSP 3.17) rather
             // than publish diagnostics by themselves (TypeScript 7).
             m_pull =
                 result.toObject().value("capabilities").toObject().contains("diagnosticProvider");
             notify(QStringLiteral("initialized"), QJsonObject{});
             setState(State::Ready);
             for (const auto &w : std::exchange(m_waiting, {}))
                 w();
         },
         timer});
    send({{"id", id}, {"method", "initialize"}, {"params", params}});
}

void LspClient::stop()
{
    if (m_state == State::Stopped)
        return;
    const bool ready = m_state == State::Ready;
    setState(State::Stopped);
    failAll(tr("The language server was stopped."));
    if (m_process.state() == QProcess::NotRunning)
        return;
    if (ready) {
        // Polite first; killed if it does not leave.
        send({{"id", m_nextId++}, {"method", "shutdown"}});
        send({{"method", "exit"}});
        QTimer::singleShot(2000, this, [this] {
            if (m_process.state() != QProcess::NotRunning)
                m_tree.kill();
        });
    } else {
        m_tree.kill();
    }
}

void LspClient::send(const QJsonObject &message)
{
    QJsonObject m = message;
    m.insert("jsonrpc", "2.0");
    const QByteArray body = QJsonDocument(m).toJson(QJsonDocument::Compact);
    m_process.write("Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
}

void LspClient::notify(const QString &method, const QJsonObject &params)
{
    if (m_state != State::Ready && method != QLatin1String("initialized")) {
        if (m_state == State::Starting)
            m_waiting.append([this, method, params] { notify(method, params); });
        return;
    }
    send({{"method", method}, {"params", params}});
}

void LspClient::request(const QString &method, const QJsonObject &params, Callback done,
                        int timeoutMs)
{
    if (m_state == State::Starting) {
        m_waiting.append(
            [this, method, params, done, timeoutMs] { request(method, params, done, timeoutMs); });
        return;
    }
    if (m_state != State::Ready) {
        if (done)
            done({}, m_error.isEmpty() ? tr("The language server is not running.") : m_error);
        return;
    }
    const qint64 id = m_nextId++;
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, id, method] {
        if (!m_pending.contains(id))
            return;
        const Pending p = m_pending.take(id);
        p.timer->deleteLater();
        send({{"method", "$/cancelRequest"}, {"params", QJsonObject{{"id", id}}}});
        if (p.done)
            p.done({}, tr("The language server did not answer %1 in time.").arg(method));
    });
    timer->start(timeoutMs);
    m_pending.insert(id, {std::move(done), timer});
    send({{"id", id}, {"method", method}, {"params", params}});
}

bool LspClient::sync(const QString &path)
{
    QFile f(path);
    if (QFileInfo(path).size() > kMaxFile || !f.open(QIODevice::ReadOnly))
        return false;
    syncText(path, QString::fromUtf8(f.readAll()));
    return true;
}

void LspClient::syncText(const QString &path, const QString &text)
{
    const QByteArray hash = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1);
    const QString k = key(path);
    Doc &d = m_docs[k];
    if (d.version > 0 && d.hash == hash)
        return; // unchanged: what the server has is current
    const QString uri = uriFor(path);
    d.hash = hash;
    d.fresh = false;
    if (d.version == 0) {
        d.version = 1;
        notify(QStringLiteral("textDocument/didOpen"),
               {{"textDocument", QJsonObject{{"uri", uri},
                                             {"languageId", lspLanguageId(m_config, path)},
                                             {"version", d.version},
                                             {"text", text}}}});
    } else {
        ++d.version;
        notify(QStringLiteral("textDocument/didChange"),
               {{"textDocument", QJsonObject{{"uri", uri}, {"version", d.version}}},
                {"contentChanges", QJsonArray{QJsonObject{{"text", text}}}}});
    }
}

QList<LspDiagnostic> LspClient::diagnostics(const QString &path, bool *fresh) const
{
    const auto it = m_docs.constFind(key(path));
    if (fresh)
        *fresh = it != m_docs.cend() && it->fresh;
    return it != m_docs.cend() ? it->diagnostics : QList<LspDiagnostic>();
}

void LspClient::onReadyRead()
{
    m_buffer += m_process.readAllStandardOutput();
    for (;;) {
        const qsizetype end = m_buffer.indexOf("\r\n\r\n");
        if (end < 0)
            break;
        qsizetype length = -1;
        for (const QByteArray &line : m_buffer.left(end).split('\n')) {
            const qsizetype c = line.indexOf(':');
            if (c > 0 && line.left(c).trimmed().toLower() == "content-length")
                length = line.mid(c + 1).trimmed().toLongLong();
        }
        if (length < 0 || length > kMaxMessage) {
            m_buffer.clear(); // not a framed message: drop what came
            return;
        }
        if (m_buffer.size() < end + 4 + length)
            break;
        const QByteArray body = m_buffer.mid(end + 4, length);
        m_buffer.remove(0, end + 4 + length);
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (doc.isObject())
            onMessage(doc.object());
    }
}

void LspClient::onMessage(const QJsonObject &m)
{
    const bool hasId = m.contains("id");
    const QString method = m.value("method").toString();
    if (hasId && method.isEmpty()) { // an answer
        const qint64 id = m.value("id").toInteger(-1);
        if (!m_pending.contains(id))
            return;
        const Pending p = m_pending.take(id);
        p.timer->deleteLater();
        if (p.done) {
            if (m.contains("error"))
                p.done({}, m.value("error").toObject().value("message").toString(tr("error")));
            else
                p.done(m.value("result"), {});
        }
        return;
    }
    if (hasId) { // a request from the server: answer what a client is expected to
        QJsonValue result = QJsonValue::Null;
        if (method == QLatin1String("workspace/configuration")) {
            QJsonArray empty;
            for (int i = 0; i < m.value("params").toObject().value("items").toArray().size(); ++i)
                empty.append(QJsonValue::Null);
            result = empty;
        } else if (method == QLatin1String("workspace/workspaceFolders")) {
            result = QJsonArray{
                QJsonObject{{"uri", uriFor(m_root)}, {"name", QFileInfo(m_root).fileName()}}};
        } else if (method != QLatin1String("client/registerCapability") &&
                   method != QLatin1String("client/unregisterCapability") &&
                   method != QLatin1String("window/workDoneProgress/create") &&
                   method != QLatin1String("window/showMessageRequest")) {
            send({{"id", m.value("id")},
                  {"error", QJsonObject{{"code", -32601}, {"message", "Method not found"}}}});
            return;
        }
        send({{"id", m.value("id")}, {"result", result}});
        return;
    }
    if (method == QLatin1String("textDocument/publishDiagnostics")) {
        const QJsonObject p = m.value("params").toObject();
        const QString path = pathFor(p.value("uri").toString());
        // An answer for an older text is not the current one.
        if (p.contains("version") && p.value("version").toInt() != m_docs.value(key(path)).version)
            return;
        store(path, p.value("diagnostics").toArray());
    }
}

void LspClient::pullDiagnostics(const QString &path, std::function<void()> done)
{
    request(QStringLiteral("textDocument/diagnostic"),
            {{"textDocument", QJsonObject{{"uri", uriFor(path)}}}},
            [this, path, done](const QJsonValue &result, const QString &error) {
                const QJsonObject r = result.toObject();
                // "full" carries the items; "unchanged" means what was there is still right.
                if (error.isEmpty() && r.value("kind").toString() != QLatin1String("unchanged"))
                    store(path, r.value("items").toArray());
                else if (error.isEmpty())
                    m_docs[key(path)].fresh = true;
                if (done)
                    done();
            });
}

void LspClient::store(const QString &path, const QJsonArray &items)
{
    {
        Doc &d = m_docs[key(path)];
        d.diagnostics.clear();
        for (const auto &v : items) {
            const QJsonObject o = v.toObject();
            const QJsonObject range = o.value("range").toObject();
            const QJsonObject start = range.value("start").toObject();
            const QJsonObject end = range.value("end").toObject();
            LspDiagnostic diag;
            diag.line = start.value("line").toInt();
            diag.character = start.value("character").toInt();
            diag.endLine = end.value("line").toInt(diag.line);
            diag.endCharacter = end.value("character").toInt(diag.character);
            diag.severity = o.value("severity").toInt(1);
            diag.message = o.value("message").toString();
            diag.source = o.value("source").toString();
            const QJsonValue code = o.value("code");
            diag.code = code.isDouble() ? QString::number(code.toInt()) : code.toString();
            d.diagnostics << diag;
        }
        d.fresh = true;
    }
    emit diagnosticsChanged(path);
}

} // namespace skyrix
