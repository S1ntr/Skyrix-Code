#pragma once

#include <QHash>
#include <QObject>
#include <QVariantList>

#include "lsp/LspClient.h"

#include <functional>
#include <memory>

namespace skyrix {

// The language servers of the open projects: one per project and server, started the first
// time a file it serves is asked about, kept running for later questions.
class LspHost : public QObject {
    Q_OBJECT
public:
    explicit LspHost(QString userConfig, QObject *parent = nullptr);
    ~LspHost() override;

    QString userConfig() const { return m_userConfig; }
    // The server for `path` in `root`, started when needed; nullptr with `why` when no
    // server serves the file type.
    LspClient *client(const QString &root, const QString &path, QString *why = nullptr);
    // Only a server that already runs (diagnostics after an edit start nothing new).
    LspClient *running(const QString &root, const QString &path) const;
    // Sends the file's current text and calls `done` with its diagnostics once the server
    // published them, or after `timeoutMs` with what it has.
    void diagnostics(LspClient *client, const QString &path, int timeoutMs,
                     std::function<void(const QList<LspDiagnostic> &, bool fresh)> done);
    void stopAll();
    // For the UI: [{name, root, state: starting|ready|failed, error, command}]
    QVariantList servers(const QString &root) const;

signals:
    void changed();

private:
    QString m_userConfig;
    QHash<QString, LspClient *> m_clients; // "<root>|<server name>"
};

} // namespace skyrix
