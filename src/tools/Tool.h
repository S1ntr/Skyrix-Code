#pragma once

#include <functional>

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include "providers/ProviderTypes.h"

namespace skyrix {

// What a tool can do, which decides how the permission mode treats it.
enum class ToolKind {
    Read,    // inspects files, never changes anything
    Edit,    // changes files in the project
    Execute, // runs arbitrary commands
    Network, // reads from the internet (web_search, web_fetch)
};

struct ToolContext {
    QString projectRoot; // absolute, cleaned; file tools resolve relative paths here
    QString sessionId;
    // Called with a file's absolute path before a tool changes a file it could not name in
    // paths() beforehand (a rename across the project): the session keeps it for rewind.
    std::function<void(const QString &)> beforeWrite;
};

struct ToolResult {
    QString content; // returned to the model
    bool isError = false;
    QString meta; // short status for the transcript row ("+3 −1", "exit 0", "120 lines")
    // Pictures that go to the model with the result: image blocks by reference
    // ({type: image, source: {base64, data ""}, skyrix_file}), see attachmentBlock().
    QJsonArray images;
    // A file edit: what changed (core/EditPatch), shown as code in the transcript.
    QJsonArray patch;
};

// One running tool invocation. Emits finished() exactly once.
class ToolJob : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void cancel() {}
    // The turn does not wait any longer: what runs goes on in the background and the job
    // finishes now, saying where to find it. false = there is nothing to move.
    virtual bool moveToBackground() { return false; }

signals:
    void finished(const skyrix::ToolResult &result);
    // Output while it runs (a shell command's stdout and stderr), raw bytes as they come.
    void output(const QByteArray &chunk);
};

// Completes on the next event loop turn with a precomputed result (file tools).
class ImmediateJob : public ToolJob {
    Q_OBJECT
public:
    ImmediateJob(ToolResult result, QObject *parent) : ToolJob(parent), m_result(std::move(result))
    {
        QTimer::singleShot(0, this, [this] {
            if (!m_cancelled)
                emit finished(m_result);
        });
    }
    void cancel() override { m_cancelled = true; }

private:
    ToolResult m_result;
    bool m_cancelled = false;
};

class ITool {
public:
    virtual ~ITool() = default;
    virtual QString name() const = 0;
    virtual QString description() const = 0;
    virtual QJsonObject inputSchema() const = 0;
    virtual ToolKind kind() const = 0;
    // Offered to the model only while it can work (e.g. the browser tools need the panel).
    virtual bool available() const { return true; }
    // Transcript label for a call, e.g. "src/main.cpp" or "ctest --preset dev".
    virtual QString title(const QJsonObject &input) const = 0;
    // Icon name from assets/icons.
    virtual QString icon() const = 0;
    // Text shown when asking for approval (command, or a diff of the change).
    virtual QString preview(const QJsonObject &input, const ToolContext &ctx) const
    {
        return title(input);
    }
    // Files the call reads or writes (absolute), for the permission check.
    virtual QStringList paths(const QJsonObject &input, const ToolContext &ctx) const
    {
        Q_UNUSED(input);
        Q_UNUSED(ctx);
        return {};
    }
    virtual ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) = 0;

    ToolSpec spec() const { return {name(), description(), inputSchema()}; }
};

// Resolves `path` (relative to the project root, or absolute) to a clean absolute path.
QString resolvePath(const ToolContext &ctx, const QString &path);
// True when `absPath` is the project root or inside it.
bool isInsideProject(const ToolContext &ctx, const QString &absPath);

} // namespace skyrix
