#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QProcess>
#include <QTimer>

#include "lsp/LspServers.h"
#include "platform/ProcessTree.h"

#include <functional>

namespace skyrix {

struct LspDiagnostic {
    int line = 0, character = 0; // 0-based, as LSP counts (UTF-16 units)
    int severity = 1;            // 1 error, 2 warning, 3 information, 4 hint
    QString message, source, code;
    int endLine = -1, endCharacter = 0; // -1: the server gave no end
};

// One language server process for one project folder: JSON-RPC with Content-Length
// framing on stdin/stdout, the initialize handshake, open documents kept in sync (full
// text) and the diagnostics the server publishes. Never blocks the UI thread.
class LspClient : public QObject {
    Q_OBJECT
public:
    enum class State { Starting, Ready, Failed, Stopped };
    using Callback = std::function<void(const QJsonValue &result, const QString &error)>;

    LspClient(LspServerConfig config, QString root, QObject *parent = nullptr);
    ~LspClient() override;

    const LspServerConfig &config() const { return m_config; }
    QString root() const { return m_root; }
    State state() const { return m_state; }
    QString error() const { return m_error; }

    void start();
    void stop();
    // Queued until the handshake is done; `done` runs exactly once.
    void request(const QString &method, const QJsonObject &params, Callback done,
                 int timeoutMs = 30000);
    void notify(const QString &method, const QJsonObject &params);

    // Opens the file in the server, or sends its new text when it changed on disk. Returns
    // false when the file cannot be read.
    bool sync(const QString &path);
    // The same with text that is not on disk (an editor's unsaved changes).
    void syncText(const QString &path, const QString &text);
    // Diagnostics the server published for the file's current text; `fresh` says whether
    // they came after the last sync.
    QList<LspDiagnostic> diagnostics(const QString &path, bool *fresh = nullptr) const;
    // Whether the server is asked for diagnostics (textDocument/diagnostic) rather than
    // publishing them by itself; `pullDiagnostics` asks and stores the answer.
    bool pulls() const { return m_pull; }
    void pullDiagnostics(const QString &path, std::function<void()> done);

    static QString uriFor(const QString &path);
    static QString pathFor(const QString &uri);
    static QString key(const QString &path); // compare paths (case-insensitive on Windows)

signals:
    void stateChanged();
    void diagnosticsChanged(const QString &path);

private:
    struct Pending {
        Callback done;
        QTimer *timer = nullptr;
    };
    void launch(const QString &program, const QStringList &args);
    void send(const QJsonObject &message);
    void onReadyRead();
    void onMessage(const QJsonObject &m);
    void setState(State s, const QString &error = {});
    void failAll(const QString &error);
    void store(const QString &path, const QJsonArray &items);

    LspServerConfig m_config;
    QString m_root;
    QProcess m_process;
    ProcessTree m_tree;
    QByteArray m_buffer;
    State m_state = State::Stopped;
    bool m_pull = false;
    QString m_error;
    qint64 m_nextId = 1;
    QHash<qint64, Pending> m_pending;
    QList<std::function<void()>> m_waiting; // requests before the handshake finished
    struct Doc {
        int version = 0;
        QByteArray hash;
        QList<LspDiagnostic> diagnostics;
        bool fresh = false;
    };
    QHash<QString, Doc> m_docs; // by key()
};

} // namespace skyrix
