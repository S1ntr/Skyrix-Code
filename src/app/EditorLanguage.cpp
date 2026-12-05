// EditorController: what the project's language server knows about the open file. The
// editor's text (unsaved too) goes to the server once typing pauses; its diagnostics come
// back as underlines, hover shows a symbol's type and docs, Ctrl+click opens its definition.
// The server is the same one the agent's `lsp` tool talks to (LspHost, one per project).

#include "app/EditorController.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>

#include "lsp/LspHost.h"
#include "tools/LspTool.h"

namespace skyrix {

void EditorController::setLspHost(LspHost *host)
{
    if (m_lsp)
        disconnect(m_lsp, nullptr, this, nullptr);
    m_lsp = host;
    if (!m_lspWired) {
        m_lspWired = true;
        m_lspSync.setSingleShot(true);
        m_lspSync.setInterval(350);
        connect(&m_lspSync, &QTimer::timeout, this, &EditorController::syncLsp);
        // A file opened, switched to or read again: the server sees it right away.
        connect(this, &EditorController::textReloaded, this, [this] {
            if (!m_lsp)
                return;
            m_client.clear();
            updateDiagnostics();
            emit lspChanged();
            QTimer::singleShot(0, this, &EditorController::syncLsp);
        });
    }
    if (host)
        connect(host, &LspHost::changed, this, &EditorController::lspChanged);
}

LspClient *EditorController::lspClient(bool start)
{
    if (!m_lsp || !cur() || !cur()->problem.isEmpty() || image())
        return nullptr;
    const QString file = absolute(cur()->path);
    LspClient *c = start ? m_lsp->client(m_root, file) : m_lsp->running(m_root, file);
    if (c && !m_watched.contains(c)) {
        m_watched.insert(c);
        connect(c, &LspClient::diagnosticsChanged, this, [this, c](const QString &path) {
            if (c == m_client && cur() &&
                LspClient::key(path) == LspClient::key(absolute(cur()->path)))
                updateDiagnostics();
        });
        // Ready after starting: the open file goes in now (requests before it are queued).
        connect(c, &LspClient::stateChanged, this, [this, c] {
            if (c == m_client)
                emit lspChanged();
            if (c == m_client && c->state() == LspClient::State::Ready)
                syncLsp();
        });
        connect(c, &QObject::destroyed, this, [this, c] { m_watched.remove(c); });
    }
    if (c && c != m_client) {
        m_client = c;
        emit lspChanged();
    }
    return c;
}

void EditorController::syncLsp()
{
    LspClient *c = lspClient(true);
    if (!c)
        return;
    const QString file = absolute(cur()->path);
    c->syncText(file, cur()->text);
    if (c->state() == LspClient::State::Ready && c->pulls()) {
        QPointer<EditorController> self(this);
        c->pullDiagnostics(file, [self] {
            if (self)
                self->updateDiagnostics();
        });
    }
}

void EditorController::updateDiagnostics()
{
    QVariantList list;
    if (m_client && cur()) {
        for (const LspDiagnostic &d : m_client->diagnostics(absolute(cur()->path)))
            list.append(QVariantMap{{"line", d.line},
                                    {"character", d.character},
                                    {"endLine", d.endLine < 0 ? d.line : d.endLine},
                                    {"endCharacter", d.endLine < 0 ? d.character : d.endCharacter},
                                    {"severity", d.severity},
                                    {"message", d.message},
                                    {"source", d.source},
                                    {"code", d.code}});
    }
    if (list == m_diagnostics)
        return;
    m_diagnostics = list;
    emit diagnosticsChanged();
}

QString EditorController::lspState() const
{
    if (!m_client)
        return {};
    switch (m_client->state()) {
    case LspClient::State::Starting:
        return QStringLiteral("starting");
    case LspClient::State::Ready:
        return QStringLiteral("ready");
    case LspClient::State::Failed:
        return QStringLiteral("failed");
    case LspClient::State::Stopped:
        return {};
    }
    return {};
}

QString EditorController::lspName() const { return m_client ? m_client->config().name : QString(); }

QString EditorController::lspError() const { return m_client ? m_client->error() : QString(); }

void EditorController::hover(int line, int character)
{
    LspClient *c = lspClient(false);
    if (!c || c->state() != LspClient::State::Ready)
        return emit hoverReady(line, character, {});
    const int ticket = ++m_hoverTicket;
    QPointer<EditorController> self(this);
    c->syncText(absolute(cur()->path), cur()->text);
    c->request(
        QStringLiteral("textDocument/hover"),
        {{"textDocument", QJsonObject{{"uri", LspClient::uriFor(absolute(cur()->path))}}},
         {"position", QJsonObject{{"line", line}, {"character", character}}}},
        [self, ticket, line, character](const QJsonValue &result, const QString &) {
            if (!self || ticket != self->m_hoverTicket) // a newer hover wins
                return;
            emit self->hoverReady(line, character, LspTool::formatHover(result));
        },
        8000);
}

void EditorController::gotoDefinition(int line, int character)
{
    LspClient *c = lspClient(false);
    if (!c || c->state() != LspClient::State::Ready) {
        emit notice(c ? tr("The language server is still starting.")
                      : tr("No language server for this file."));
        return;
    }
    c->syncText(absolute(cur()->path), cur()->text);
    QPointer<EditorController> self(this);
    c->request(
        QStringLiteral("textDocument/definition"),
        {{"textDocument", QJsonObject{{"uri", LspClient::uriFor(absolute(cur()->path))}}},
         {"position", QJsonObject{{"line", line}, {"character", character}}}},
        [self](const QJsonValue &result, const QString &error) {
            if (!self)
                return;
            // Location, Location[] or LocationLink[]: the first one.
            const QJsonArray all = result.toArray();
            const QJsonObject loc = result.isArray()
                                        ? (all.isEmpty() ? QJsonObject() : all.first().toObject())
                                        : result.toObject();
            const QString uri = loc.contains("targetUri") ? loc.value("targetUri").toString()
                                                          : loc.value("uri").toString();
            const QJsonObject start =
                (loc.contains("targetSelectionRange") ? loc.value("targetSelectionRange")
                                                      : loc.value("range"))
                    .toObject()
                    .value("start")
                    .toObject();
            if (uri.isEmpty()) {
                emit self->notice(error.isEmpty() ? tr("No definition found.") : error);
                return;
            }
            const QString path = QDir::cleanPath(LspClient::pathFor(uri));
            if (!self->inside(path)) {
                emit self->notice(tr("Defined outside the project: %1:%2")
                                      .arg(QDir::toNativeSeparators(path))
                                      .arg(start.value("line").toInt() + 1));
                return;
            }
            const int at = self->open(QDir(self->m_root).relativeFilePath(path));
            if (at >= 0)
                emit self->revealPosition(start.value("line").toInt(),
                                          start.value("character").toInt());
        },
        10000);
}

} // namespace skyrix
