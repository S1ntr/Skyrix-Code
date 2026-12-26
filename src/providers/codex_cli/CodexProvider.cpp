#include "providers/codex_cli/CodexProvider.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>

#include "core/EditPatch.h"
#include "providers/claude_cli/ClaudeCliProvider.h"
#include "providers/claude_cli/PermissionBridge.h"
#include "providers/codex_cli/CodexInfo.h"

namespace skyrix::codexcli {

namespace {

constexpr int kMaxResult = 20000; // characters of a tool's output kept in the stored turn

QString textOfContent(const QJsonArray &items)
{
    QStringList parts;
    for (const auto &v : items) {
        const QJsonObject o = v.toObject();
        if (o.value("type").toString() == QLatin1String("text") ||
            o.value("type").toString() == QLatin1String("inputText"))
            parts << o.value("text").toString();
    }
    return parts.join(QLatin1Char('\n'));
}

// Dev: SKYRIX_CODEX_TRACE=<file> appends every app-server line (conversation content, no
// credentials) to make fixtures. Off unless set.
void trace(const QByteArray &line)
{
    static const QString path = qEnvironmentVariable("SKYRIX_CODEX_TRACE");
    if (path.isEmpty())
        return;
    QFile f(path);
    if (f.open(QIODevice::Append))
        f.write(line + '\n');
}

} // namespace

// --- EventDecoder ------------------------------------------------------------------

QString EventDecoder::toolName(const QJsonObject &item)
{
    const QString type = item.value("type").toString();
    if (type == QLatin1String("commandExecution"))
        return QStringLiteral("shell");
    if (type == QLatin1String("fileChange"))
        return QStringLiteral("apply_patch");
    if (type == QLatin1String("mcpToolCall"))
        return QStringLiteral("mcp__%1__%2")
            .arg(item.value("server").toString(), item.value("tool").toString());
    // (Skyrix's own tools come back as mcp__skyrix__<name>: ToolLabels shows them as Skyrix's.)
    if (type == QLatin1String("webSearch"))
        return QStringLiteral("web_search");
    if (type == QLatin1String("imageView"))
        return QStringLiteral("read_file");
    if (type == QLatin1String("dynamicToolCall"))
        return item.value("tool").toString();
    if (type == QLatin1String("collabAgentToolCall"))
        return QStringLiteral("agent");
    return {};
}

QJsonObject EventDecoder::toolInput(const QJsonObject &item)
{
    const QString type = item.value("type").toString();
    if (type == QLatin1String("commandExecution"))
        return {{"command", item.value("command")}, {"cwd", item.value("cwd")}};
    if (type == QLatin1String("fileChange")) {
        const QJsonArray changes = item.value("changes").toArray();
        QStringList diffs;
        QJsonArray files;
        QJsonArray patch; // what changed, shown as code (core/EditPatch)
        for (const auto &v : changes) {
            const QJsonObject c = v.toObject();
            const QString diff = c.value("diff").toString();
            const QString kind = c.value("kind").toObject().value("type").toString();
            diffs << diff;
            files.append(QJsonObject{{"path", c.value("path")}, {"kind", kind}});
            // An update is a unified diff; an added (deleted) file comes as its text.
            const bool unified =
                diff.startsWith(QLatin1String("@@")) || diff.contains(QLatin1String("\n@@"));
            const QJsonArray p = unified                           ? patchFromUnifiedDiff(diff)
                                 : kind == QLatin1String("add")    ? editPatch(QString(), diff, 0)
                                 : kind == QLatin1String("delete") ? editPatch(diff, QString(), 0)
                                                                   : QJsonArray();
            for (const auto &h : p) {
                QJsonObject hunk = h.toObject();
                if (changes.size() > 1)
                    hunk.insert("file", c.value("path").toString());
                patch.append(hunk);
            }
        }
        const QString target = changes.size() == 1
                                   ? changes.first().toObject().value("path").toString()
                                   : QObject::tr("%n files", "", int(changes.size()));
        return {{"file_path", target},
                {"files", files},
                {"diff", diffs.join(QLatin1Char('\n'))},
                {"patch", patch}};
    }
    if (type == QLatin1String("mcpToolCall") || type == QLatin1String("dynamicToolCall"))
        return item.value("arguments").toObject();
    if (type == QLatin1String("imageView"))
        return {{"path", item.value("path")}};
    QJsonObject rest = item;
    for (const char *k : {"type", "id", "startedAtMs", "completedAtMs", "status"})
        rest.remove(QLatin1String(k));
    return rest;
}

QString EventDecoder::toolOutput(const QJsonObject &item, bool *isError)
{
    const QString type = item.value("type").toString();
    const QString status = item.value("status").toString();
    *isError = status == QLatin1String("failed") || status == QLatin1String("declined");
    if (type == QLatin1String("commandExecution")) {
        QString out = item.value("aggregatedOutput").toString();
        const QJsonValue code = item.value("exitCode");
        if (code.isDouble() && code.toInt() != 0) {
            *isError = true;
            out += QStringLiteral("\n(exit %1)").arg(code.toInt());
        }
        if (status == QLatin1String("declined"))
            out = QObject::tr("The user declined this command.");
        return out.trimmed();
    }
    if (type == QLatin1String("fileChange")) {
        if (status == QLatin1String("declined"))
            return QObject::tr("The user declined this change.");
        QStringList paths;
        for (const auto &v : item.value("changes").toArray())
            paths << v.toObject().value("path").toString();
        return (*isError ? QObject::tr("Could not apply the change: %1")
                         : QObject::tr("Changed %1"))
            .arg(paths.join(QStringLiteral(", ")));
    }
    if (type == QLatin1String("mcpToolCall")) {
        if (const QJsonObject err = item.value("error").toObject(); !err.isEmpty()) {
            *isError = true;
            return err.value("message").toString();
        }
        return textOfContent(item.value("result").toObject().value("content").toArray());
    }
    if (type == QLatin1String("dynamicToolCall")) {
        if (item.value("success").isBool() && !item.value("success").toBool())
            *isError = true;
        return textOfContent(item.value("contentItems").toArray());
    }
    return {};
}

int EventDecoder::blockFor(const QString &itemId, const QString &kind, QList<AgentEvent> &out)
{
    if (const auto it = m_blockOf.constFind(itemId); it != m_blockOf.cend())
        return *it;
    const int index = m_nextBlock++;
    m_blockOf.insert(itemId, index);
    m_text.insert(index,
                  QJsonObject{{"type", kind}, {kind, QString()}, {"skyrix_at", m_blocks.size()}});
    m_blocks.append(QJsonObject{{"type", kind}, {kind, QString()}});
    AgentEvent e;
    e.type = AgentEvent::Type::BlockStart;
    e.blockIndex = index;
    e.blockKind = kind;
    out << e;
    return index;
}

QList<AgentEvent> EventDecoder::consume(const QJsonObject &m)
{
    QList<AgentEvent> out;
    if (m_finished)
        return out;
    const QString method = m.value("method").toString();
    const QJsonObject p = m.value("params").toObject();
    auto append = [this](int index, const QString &kind, const QString &delta) {
        QJsonObject b = m_text.value(index);
        b.insert(kind, b.value(kind).toString() + delta);
        m_text.insert(index, b);
        const int at = b.value("skyrix_at").toInt();
        m_blocks[at] = QJsonObject{{"type", kind}, {kind, b.value(kind)}};
    };

    if (method == QLatin1String("turn/started")) {
        if (!m_started) {
            m_turnId = p.value("turn").toObject().value("id").toString();
            m_threadId = p.value("threadId").toString();
            m_started = true;
            AgentEvent e;
            e.type = AgentEvent::Type::MessageStart;
            e.model = m_model;
            out << e;
        }
        return out;
    }
    if (method == QLatin1String("item/agentMessage/delta")) {
        const int i = blockFor(p.value("itemId").toString(), QStringLiteral("text"), out);
        append(i, QStringLiteral("text"), p.value("delta").toString());
        AgentEvent e;
        e.type = AgentEvent::Type::TextDelta;
        e.blockIndex = i;
        e.text = p.value("delta").toString();
        out << e;
        return out;
    }
    // A command prints while it runs: shown live in its row (item/completed has it all).
    if (method == QLatin1String("item/commandExecution/outputDelta")) {
        const QString id = p.value("itemId").toString();
        if (!m_toolBlock.contains(id))
            return out;
        AgentEvent e;
        e.type = AgentEvent::Type::ToolOutput;
        e.toolId = id;
        e.text = p.value("delta").toString();
        if (!e.text.isEmpty())
            out << e;
        return out;
    }
    if (method == QLatin1String("item/reasoning/summaryTextDelta") ||
        method == QLatin1String("item/reasoning/textDelta")) {
        const int i = blockFor(p.value("itemId").toString(), QStringLiteral("thinking"), out);
        append(i, QStringLiteral("thinking"), p.value("delta").toString());
        AgentEvent e;
        e.type = AgentEvent::Type::ThinkingDelta;
        e.blockIndex = i;
        e.text = p.value("delta").toString();
        out << e;
        return out;
    }
    if (method == QLatin1String("item/started") || method == QLatin1String("item/completed")) {
        const bool done = method == QLatin1String("item/completed");
        const QJsonObject item = p.value("item").toObject();
        const QString type = item.value("type").toString();
        const QString id = item.value("id").toString();
        if (type == QLatin1String("agentMessage") || type == QLatin1String("reasoning")) {
            const QString kind = type == QLatin1String("agentMessage") ? QStringLiteral("text")
                                                                       : QStringLiteral("thinking");
            const bool known = m_blockOf.contains(id);
            if (!done && known)
                return out;
            // Text that arrived without deltas (or the whole reasoning summary) at the end.
            QString full = kind == QLatin1String("text") ? item.value("text").toString() : [&item] {
                QStringList s;
                for (const auto &v : item.value("summary").toArray())
                    s << v.toString();
                return s.join(QStringLiteral("\n\n"));
            }();
            if (!done && full.isEmpty()) {
                if (kind == QLatin1String("text"))
                    blockFor(id, kind, out);
                return out; // reasoning starts with its first delta (often never)
            }
            if (!done)
                return out;
            if (!known && full.isEmpty())
                return out;
            const int i = blockFor(id, kind, out);
            const QString have = m_text.value(i).value(kind).toString();
            if (full.startsWith(have) && full.size() > have.size()) {
                const QString rest = full.mid(have.size());
                append(i, kind, rest);
                AgentEvent d;
                d.type = kind == QLatin1String("text") ? AgentEvent::Type::TextDelta
                                                       : AgentEvent::Type::ThinkingDelta;
                d.blockIndex = i;
                d.text = rest;
                out << d;
            }
            AgentEvent e;
            e.type = AgentEvent::Type::BlockStop;
            e.blockIndex = i;
            e.blockKind = kind;
            out << e;
            return out;
        }
        const QString name = toolName(item);
        if (name.isEmpty())
            return out; // plan, compaction, user message, hook prompts: nothing to show
        if (!m_toolBlock.contains(id)) {
            m_toolBlock.insert(id, int(m_blocks.size()));
            m_blocks.append(QJsonObject{{"type", "skyrix_tool"},
                                        {"id", id},
                                        {"name", name},
                                        {"input", toolInput(item)},
                                        {"result", QString()},
                                        {"is_error", false}});
            AgentEvent e;
            e.type = AgentEvent::Type::BlockStop;
            e.blockKind = QStringLiteral("tool_use");
            e.toolId = id;
            e.toolName = name;
            e.input = toolInput(item);
            out << e;
        }
        if (done) {
            bool isError = false;
            const QString text = toolOutput(item, &isError);
            QJsonObject b = m_blocks[m_toolBlock.value(id)].toObject();
            const QJsonObject input = toolInput(item); // complete now (a command's final form)
            if (b.value("input").toObject() != input) {
                // Told again: the row shows the final call (a file change's lines).
                AgentEvent again;
                again.type = AgentEvent::Type::BlockStop;
                again.blockKind = QStringLiteral("tool_use");
                again.toolId = id;
                again.toolName = name;
                again.input = input;
                out << again;
            }
            b.insert("input", input);
            b.insert("result", text.left(kMaxResult));
            b.insert("is_error", isError);
            m_blocks[m_toolBlock.value(id)] = b;
            AgentEvent e;
            e.type = AgentEvent::Type::ToolResult;
            e.toolId = id;
            e.text = text;
            e.isError = isError;
            out << e;
        }
        return out;
    }
    if (method == QLatin1String("thread/tokenUsage/updated")) {
        const QJsonObject usage = p.value("tokenUsage").toObject();
        const QJsonObject last = usage.value("last").toObject();
        const QJsonObject total = usage.value("total").toObject();
        const QString thread = p.value("threadId").toString();
        const QString turn = p.value("turnId").toString();
        const bool main = thread.isEmpty() || m_threadId.isEmpty() || thread == m_threadId;
        // Codex tells the figures again: a resumed thread's before the turn (they belong to an
        // earlier one), and whenever its limits change. Only new totals are new tokens.
        const QJsonObject known = m_totals.value(thread);
        const bool replayed =
            !m_started || (main && !turn.isEmpty() && !m_turnId.isEmpty() && turn != m_turnId);
        if (!total.isEmpty())
            m_totals.insert(thread, total);
        if (!replayed && (total.isEmpty() || total != known)) {
            const auto step = [&](const char *key) {
                const QLatin1String k(key);
                const qint64 more = total.value(k).toInteger() - known.value(k).toInteger();
                return known.isEmpty() || more < 0 ? last.value(k).toInteger() : more;
            };
            const qint64 cached = step("cachedInputTokens");
            const qint64 written = step("cacheWriteInputTokens");
            // The input counts what came from the cache and went into it.
            m_usage.inputTokens += std::max<qint64>(0, step("inputTokens") - cached - written);
            m_usage.cacheReadTokens += cached;
            m_usage.cacheWriteTokens += written;
            m_usage.outputTokens += step("outputTokens");
            // Told as it grows: a turn that is stopped or fails was spent as well.
            AgentEvent e;
            e.type = AgentEvent::Type::UsageUpdate;
            e.usage = m_usage;
            out << e;
        }
        if (!main)
            return out; // a subagent's context is not this conversation's
        const qint64 input = last.value("inputTokens").toInteger();
        AgentEvent c;
        c.type = AgentEvent::Type::ContextUpdate;
        c.usage.inputTokens = input;
        c.contextWindow = usage.value("modelContextWindow").toInteger();
        c.model = m_model;
        out << c;
        return out;
    }
    if (method == QLatin1String("account/rateLimits/updated")) {
        CodexAccountInfo info;
        readCodexLimits(p, info);
        if (info.fiveHour >= 0) {
            m_limits.fiveHour = info.fiveHour;
            m_limits.fiveHourResets = info.fiveHourResets;
        }
        if (info.weekly >= 0) {
            m_limits.weekly = info.weekly;
            m_limits.weeklyResets = info.weeklyResets;
        }
        return out;
    }
    if (method == QLatin1String("model/rerouted")) {
        m_model = p.value("toModel").toString(m_model);
        return out;
    }
    if (method == QLatin1String("error")) {
        if (!p.value("willRetry").toBool()) {
            const QJsonObject error = p.value("error").toObject();
            m_error = error.value("message").toString();
            const QJsonValue info = error.value("codexErrorInfo");
            m_usageLimit = m_usageLimit || info.toString() == QLatin1String("usageLimitExceeded") ||
                           info.toObject().contains(QLatin1String("usageLimitExceeded"));
        }
        return out;
    }
    if (method == QLatin1String("turn/completed")) {
        const QJsonObject turn = p.value("turn").toObject();
        const QString status = turn.value("status").toString();
        m_finished = true;
        if (status == QLatin1String("completed")) {
            AgentEvent e;
            e.type = AgentEvent::Type::MessageStop;
            e.stopReason = QStringLiteral("end_turn");
            e.usage = m_usage;
            out << e;
            return out;
        }
        m_failed = true;
        const QJsonObject error = turn.value("error").toObject();
        const QString why = error.value("message").toString();
        // The plan's limit is used up: "usageLimitExceeded" (a string, or an object keyed
        // by it), or Codex's words for it.
        const QJsonValue info = error.value("codexErrorInfo");
        static const QRegularExpression limitWords(
            QStringLiteral(R"(usage limit|hit your (?:[\w-]+ )?limit)"),
            QRegularExpression::CaseInsensitiveOption);
        const bool usageLimit = m_usageLimit ||
                                info.toString() == QLatin1String("usageLimitExceeded") ||
                                info.toObject().contains(QLatin1String("usageLimitExceeded")) ||
                                limitWords.match(why.isEmpty() ? m_error : why).hasMatch();
        m_error = !why.isEmpty()       ? why
                  : !m_error.isEmpty() ? m_error
                  : status == QLatin1String("interrupted")
                      ? QObject::tr("The turn was stopped.")
                      : QObject::tr("Codex reported an error.");
        AgentEvent e;
        e.type = AgentEvent::Type::Error;
        e.errorType = status == QLatin1String("interrupted") ? QStringLiteral("interrupted")
                      : usageLimit                           ? QStringLiteral("usage_limit")
                                                             : QStringLiteral("cli_error");
        e.text = m_error;
        out << e;
        return out;
    }
    return out;
}

QJsonArray EventDecoder::assistantContent() const
{
    QJsonArray out;
    for (const auto &v : m_blocks) {
        const QJsonObject b = v.toObject();
        const QString type = b.value("type").toString();
        if (type == QLatin1String("text") && b.value("text").toString().isEmpty())
            continue;
        if (type == QLatin1String("thinking") && b.value("thinking").toString().isEmpty())
            continue;
        out.append(b);
    }
    return out;
}

// --- Stream ------------------------------------------------------------------------

QString Stream::approvalPolicyFor(const QString &mode)
{
    // Plan: nothing to approve (read-only, Codex is told to plan). Ask and Auto-edit: Codex
    // asks for what its sandbox does not allow. Full auto: never asks.
    if (mode == QLatin1String("plan") || mode == QLatin1String("full"))
        return QStringLiteral("never");
    if (mode == QLatin1String("auto"))
        return QStringLiteral("untrusted"); // edits in the workspace go; commands ask
    return QStringLiteral("on-request");
}

QString Stream::sandboxFor(const QString &mode)
{
    if (mode == QLatin1String("full"))
        return QStringLiteral("danger-full-access");
    if (mode == QLatin1String("auto"))
        return QStringLiteral("workspace-write");
    return QStringLiteral("read-only"); // Ask: every edit asks; Plan: nothing changes
}

Stream::Stream(Setup setup, std::function<void(const LimitReport &)> limitSink,
               std::function<void(bool, const QString &, const QJsonArray &, bool)> outcomeSink,
               QObject *parent)
    : ProviderStream(parent), m_setup(std::move(setup)), m_limitSink(std::move(limitSink)),
      m_outcomeSink(std::move(outcomeSink)), m_cli(new claudecli::CliProcess(this)),
      m_proc(&m_cli->proc)
{
    connect(m_proc, &QProcess::readyReadStandardOutput, this, &Stream::onStdout);
    connect(m_proc, &QProcess::readyReadStandardError, this,
            [this] { m_stderr = (m_stderr + m_proc->readAllStandardError()).right(8000); });
    connect(m_proc, &QProcess::finished, this, [this](int code) {
        onStdout();
        if (m_done)
            return;
        QString err = QString::fromUtf8(m_stderr).trimmed();
        if (err.isEmpty())
            err = tr("Codex exited (code %1) before finishing the turn.").arg(code);
        fail(QStringLiteral("cli_error"), err.right(1500));
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            fail(QStringLiteral("cli_missing"),
                 tr("Could not start Codex: %1").arg(m_proc->errorString()));
    });
}

Stream::~Stream()
{
    // The app-server ends at the end of its input; a moment later it is stopped.
    m_proc->closeWriteChannel();
    m_cli->release(m_done ? 3000 : 0);
}

void Stream::start()
{
    if (m_done)
        return; // stopped before it began
    if (!m_setup.account.signedIn || m_setup.account.executable.isEmpty()) {
        fail(QStringLiteral("authentication_error"),
             tr("No signed-in ChatGPT account. Add one in Settings → Subscriptions."));
        return;
    }
    // Skyrix's own tools: a local MCP server for this turn, a call answered by Skyrix.
    if (!m_setup.hostTools.isEmpty()) {
        m_bridge = new claudecli::PermissionBridge(this);
        m_bridge->setHostTools(m_setup.hostTools);
        if (!m_bridge->listen()) {
            delete m_bridge;
            m_bridge = nullptr;
        } else {
            connect(m_bridge, &claudecli::PermissionBridge::toolCalled, this,
                    [this](const QString &id, const QString &name, const QJsonObject &input,
                           const QString &callId) {
                        QPointer<claudecli::PermissionBridge> b = m_bridge;
                        if (m_done || !m_setup.runHostTool) {
                            b->answerTool(id, tr("Not available now."), true);
                            return;
                        }
                        m_setup.runHostTool(
                            name, input, callId,
                            [b, id](const QString &text, bool err, const QJsonArray &images) {
                                if (b)
                                    b->answerTool(id, text, err, images);
                            });
                    });
        }
    }
    m_cli->tree.attach(*m_proc);
    m_proc->setProcessEnvironment(m_setup.account.env);
    m_proc->setWorkingDirectory(m_setup.workingDir);
    runBehindApp(*m_proc);
    m_proc->start(m_setup.account.executable, {QStringLiteral("app-server")});
    m_initId = request(QStringLiteral("initialize"),
                       {{"clientInfo", QJsonObject{{"name", "skyrix-code"}, {"version", "1"}}}});
}

void Stream::send(const QJsonObject &message)
{
    QJsonObject m = message;
    m.insert("jsonrpc", "2.0");
    m_proc->write(QJsonDocument(m).toJson(QJsonDocument::Compact) + '\n');
}

qint64 Stream::request(const QString &method, const QJsonObject &params)
{
    const qint64 id = m_nextId++;
    send({{"id", id}, {"method", method}, {"params", params}});
    return id;
}

void Stream::onStdout()
{
    m_buffer += m_proc->readAllStandardOutput();
    qsizetype nl;
    while ((nl = m_buffer.indexOf('\n')) >= 0 && !m_done) {
        const QByteArray line = m_buffer.left(nl).trimmed();
        m_buffer.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        trace(line);
        const QJsonObject m = QJsonDocument::fromJson(line).object();
        if (!m.isEmpty())
            onMessage(m);
    }
}

void Stream::onMessage(const QJsonObject &m)
{
    const bool hasId = m.contains("id");
    const QString method = m.value("method").toString();
    if (hasId && !method.isEmpty())
        return onServerRequest(m);
    if (hasId) { // an answer to one of ours
        const qint64 id = m.value("id").toInteger(-1);
        const QString error = m.value("error").toObject().value("message").toString();
        const QJsonObject result = m.value("result").toObject();
        if (id == m_initId) {
            if (!error.isEmpty())
                return fail(QStringLiteral("cli_error"), error);
            send({{"method", "initialized"}});
            if (!m_setup.skillsRoot.isEmpty()) {
                // Skyrix's skills only (the user's rule): its folder as an extra root, then
                // every other skill Codex finds (its own, the project's) switched off.
                request(QStringLiteral("skills/extraRoots/set"),
                        {{"extraRoots", QJsonArray{QDir::toNativeSeparators(m_setup.skillsRoot)}}});
                m_skillsReq =
                    request(QStringLiteral("skills/list"),
                            {{"cwds", QJsonArray{QDir::toNativeSeparators(m_setup.workingDir)}},
                             {"forceReload", true}});
                return;
            }
            openThread();
        } else if (id == m_skillsReq) {
            const QString ours = QDir::cleanPath(m_setup.skillsRoot) + QLatin1Char('/');
            for (const auto &e : result.value("data").toArray())
                for (const auto &v : e.toObject().value("skills").toArray()) {
                    const QJsonObject sk = v.toObject();
                    const QString path =
                        QDir::cleanPath(QDir::fromNativeSeparators(sk.value("path").toString()));
                    if (!sk.value("enabled").toBool() || path.startsWith(ours, Qt::CaseInsensitive))
                        continue;
                    m_skillWrites.insert(request(QStringLiteral("skills/config/write"),
                                                 {{"path", sk.value("path")}, {"enabled", false}}));
                }
            if (m_skillWrites.isEmpty())
                openThread();
        } else if (m_skillWrites.remove(id)) {
            if (m_skillWrites.isEmpty())
                openThread();
        } else if (id == m_threadReq) {
            if (!error.isEmpty() ||
                result.value("thread").toObject().value("id").toString().isEmpty())
                return fail(QStringLiteral("cli_error"),
                            error.isEmpty() ? tr("Codex did not open the conversation.") : error);
            m_threadId = result.value("thread").toObject().value("id").toString();
            startTurn();
        } else if (id == m_turnReq && !error.isEmpty()) {
            const bool auth = error.contains(QLatin1String("auth"), Qt::CaseInsensitive) ||
                              error.contains(QLatin1String("login"), Qt::CaseInsensitive);
            fail(auth ? QStringLiteral("authentication_error") : QStringLiteral("cli_error"),
                 error);
        }
        return;
    }
    m_sawOutput = true;
    for (const AgentEvent &e : m_decoder.consume(m))
        emit event(e);
    if (m_decoder.finished())
        finishOnce(!m_decoder.failed());
}

void Stream::openThread()
{
    QJsonObject params{{"cwd", QDir::toNativeSeparators(m_setup.workingDir)},
                       {"approvalPolicy", approvalPolicyFor(m_setup.mode)},
                       {"sandbox", sandboxFor(m_setup.mode)},
                       {"model", m_setup.model}};
    if (!m_setup.instructions.isEmpty())
        params.insert("developerInstructions", m_setup.instructions);
    // Skyrix's tools as an MCP server of this thread (a call may wait for the user).
    if (m_bridge)
        params.insert(
            "config",
            QJsonObject{{"mcp_servers",
                         QJsonObject{{"skyrix", QJsonObject{{"url", m_bridge->url()},
                                                            {"tool_timeout_sec", 86400}}}}}});
    if (!m_setup.threadId.isEmpty())
        params.insert("threadId", m_setup.threadId);
    m_threadReq = request(m_setup.threadId.isEmpty() ? QStringLiteral("thread/start")
                                                     : QStringLiteral("thread/resume"),
                          params);
}

void Stream::startTurn()
{
    QJsonObject params{{"threadId", m_threadId},
                       {"input", QJsonArray{QJsonObject{{"type", "text"},
                                                        {"text", m_setup.prompt},
                                                        {"text_elements", QJsonArray()}}}},
                       {"model", m_setup.model},
                       {"summary", "auto"}};
    if (!m_setup.effort.isEmpty())
        params.insert("effort", m_setup.effort);
    m_turnReq = request(QStringLiteral("turn/start"), params);
}

void Stream::onServerRequest(const QJsonObject &m)
{
    const QString method = m.value("method").toString();
    const QJsonObject p = m.value("params").toObject();
    const QJsonValue rpcId = m.value("id");
    QString tool;
    QJsonObject input;
    if (method == QLatin1String("item/commandExecution/requestApproval")) {
        tool = QStringLiteral("shell");
        input = {{"command", p.value("command")}, {"cwd", p.value("cwd")}};
    } else if (method == QLatin1String("item/fileChange/requestApproval")) {
        tool = QStringLiteral("apply_patch");
        input = {{"file_path", p.value("grantRoot").toString()}};
    } else if (method == QLatin1String("item/permissions/requestApproval")) {
        tool = QStringLiteral("permissions");
        input = {{"description", p.value("reason")}, {"permissions", p.value("permissions")}};
    }
    if (tool.isEmpty()) {
        // Questions, sign-in refreshes and other prompts Skyrix does not take: refused, so
        // the turn goes on instead of waiting.
        if (method == QLatin1String("item/tool/requestUserInput")) {
            // The first question to the question card (more are rare: they get no answer).
            const QJsonArray questions = p.value("questions").toArray();
            const QJsonObject q = questions.isEmpty() ? QJsonObject() : questions.at(0).toObject();
            if (q.isEmpty() || q.value("isSecret").toBool()) {
                send({{"id", rpcId}, {"result", QJsonObject{{"answers", QJsonObject()}}}});
                return;
            }
            QJsonArray options;
            for (const auto &v : q.value("options").toArray())
                options.append(QJsonObject{{"label", v.toObject().value("label")},
                                           {"description", v.toObject().value("description")}});
            const QString key = QStringLiteral("codex-q-") + QString::number(rpcId.toInteger());
            m_pending.insert(key, QJsonObject{{"id", rpcId},
                                              {"method", method},
                                              {"question", q.value("id").toString()}});
            AgentEvent e;
            e.type = AgentEvent::Type::PermissionRequest;
            e.toolId = key;
            e.toolName = QStringLiteral("ask_user");
            const QString header = q.value("header").toString();
            e.input = {{"question", header.isEmpty() ? q.value("question").toString()
                                                     : header + QStringLiteral(": ") +
                                                           q.value("question").toString()},
                       {"options", options},
                       {"allow_custom", options.isEmpty() || q.value("isOther").toBool()}};
            emit event(e);
        } else if (method == QLatin1String("applyPatchApproval") ||
                   method == QLatin1String("execCommandApproval")) {
            send({{"id", rpcId}, {"result", QJsonObject{{"decision", "denied"}}}});
        } else {
            send(
                {{"id", rpcId},
                 {"error", QJsonObject{{"code", -32601}, {"message", "Not supported by Skyrix"}}}});
        }
        return;
    }
    if (!p.value("reason").toString().isEmpty() && !input.contains("description"))
        input.insert("description", p.value("reason"));
    const QString key = QStringLiteral("codex-") + QString::number(rpcId.toInteger());
    m_pending.insert(key, QJsonObject{{"id", rpcId}, {"method", method}, {"params", p}});
    AgentEvent e;
    e.type = AgentEvent::Type::PermissionRequest;
    e.toolId = key;
    e.toolName = tool;
    e.input = input;
    emit event(e);
}

void Stream::answerPermission(const QString &requestId, bool allow, const QString &message)
{
    if (!m_pending.contains(requestId))
        return;
    const QJsonObject r = m_pending.take(requestId);
    const QString method = r.value("method").toString();
    QJsonObject result;
    if (method == QLatin1String("item/tool/requestUserInput")) {
        QJsonObject answers;
        if (allow && !message.isEmpty())
            answers.insert(r.value("question").toString(),
                           QJsonObject{{"answers", QJsonArray{message}}});
        send({{"id", r.value("id")}, {"result", QJsonObject{{"answers", answers}}}});
        return;
    }
    if (method == QLatin1String("item/permissions/requestApproval"))
        result = {{"permissions", allow
                                      ? r.value("params").toObject().value("permissions").toObject()
                                      : QJsonObject()},
                  {"scope", "turn"}};
    else
        result = {{"decision", allow ? "accept" : "decline"}};
    send({{"id", r.value("id")}, {"result", result}});
}

void Stream::cancel()
{
    if (m_done)
        return;
    if (!m_threadId.isEmpty() && !m_decoder.turnId().isEmpty())
        request(QStringLiteral("turn/interrupt"),
                {{"threadId", m_threadId}, {"turnId", m_decoder.turnId()}});
    for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it)
        send({{"id", it->value("id")},
              {"result",
               it->value("method").toString() == QLatin1String("item/tool/requestUserInput")
                   ? QJsonObject{{"answers", QJsonObject()}}
                   : QJsonObject{{"decision", "cancel"}}}});
    m_pending.clear();
    m_done = true;
    emit finished(false, {}, {});
}

void Stream::fail(const QString &type, const QString &message)
{
    if (m_done)
        return;
    AgentEvent e;
    e.type = AgentEvent::Type::Error;
    e.errorType = type;
    e.text = message;
    emit event(e);
    finishOnce(false);
}

void Stream::finishOnce(bool ok)
{
    if (m_done)
        return;
    m_done = true;
    LimitReport limits = m_decoder.limits();
    limits.accountId = m_setup.account.id;
    if (m_limitSink && (limits.fiveHour >= 0 || limits.weekly >= 0))
        m_limitSink(limits);
    for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it)
        send({{"id", it->value("id")},
              {"result",
               it->value("method").toString() == QLatin1String("item/tool/requestUserInput")
                   ? QJsonObject{{"answers", QJsonObject()}}
                   : QJsonObject{{"decision", "cancel"}}}});
    m_pending.clear();
    const QJsonArray content = ok ? m_decoder.assistantContent() : QJsonArray();
    if (m_outcomeSink)
        m_outcomeSink(ok, m_threadId, content, m_sawOutput);
    emit finished(ok, content, ok ? QStringLiteral("end_turn") : QString());
}

// --- Provider ----------------------------------------------------------------------

QString Provider::cliModel(const QString &modelId)
{
    return modelId.startsWith(QLatin1String("sub:codex:")) ? modelId.mid(10) : modelId;
}

QList<ModelInfo> Provider::modelsFrom(const QJsonArray &data)
{
    QList<ModelInfo> out;
    for (const auto &v : data) {
        const QJsonObject o = v.toObject();
        if (o.value("hidden").toBool())
            continue;
        ModelInfo m;
        m.id = QStringLiteral("sub:codex:") + o.value("model").toString(o.value("id").toString());
        m.displayName = o.value("displayName").toString();
        for (const auto &e : o.value("supportedReasoningEfforts").toArray())
            m.effortLevels << e.toObject().value("reasoningEffort").toString();
        m.supportsEffort = !m.effortLevels.isEmpty();
        const QJsonArray modalities = o.value("inputModalities").toArray();
        m.visionKnown = !modalities.isEmpty();
        m.supportsVision = modalities.contains(QJsonValue(QStringLiteral("image")));
        out << m;
    }
    return out;
}

QList<ModelInfo> Provider::models() const
{
    if (!isConfigured())
        return {};
    const AccountRef acc = m_account();
    if (acc.models.isEmpty())
        return {};
    if (const QString key = acc.plan + acc.models; key != m_modelsKey) {
        m_modelsKey = key;
        m_models = modelsFrom(QJsonDocument::fromJson(acc.models.toUtf8()).array());
        for (ModelInfo &m : m_models)
            m.provider = id();
    }
    return m_models;
}

bool Provider::isConfigured() const
{
    const AccountRef acc = m_account ? m_account() : AccountRef();
    return acc.signedIn && !acc.executable.isEmpty();
}

ProviderStream *Provider::stream(const ChatRequest &request, QObject *parent)
{
    AccountRef acc = m_account ? m_account() : AccountRef();
    if (m_turnsDisabled)
        acc.executable.clear(); // demo data: never spend a real plan's quota
    // A Codex thread belongs to one account (its CODEX_HOME holds it). Stored as
    // "<thread id> <history key>": resumed only while Skyrix's history is what it saw.
    const QString key = QStringLiteral("codex:%1:%2").arg(acc.id, request.sessionKey);
    const QStringList stored =
        (m_get ? m_get(key) : QString()).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const qsizetype before = request.messages.size() - 1;
    const bool resume = stored.size() == 2 && before > 0 &&
                        stored[1] == claudecli::Provider::historyKey(request.messages, before);

    Stream::Setup setup;
    setup.account = acc;
    setup.workingDir = request.workingDirectory;
    setup.model = cliModel(request.model);
    setup.mode = request.permissionMode;
    setup.threadId = resume ? stored[0] : QString();
    setup.prompt = QString::fromUtf8(claudecli::Provider::promptFor(request, !resume));
    setup.instructions = request.appendSystem;
    setup.hostTools = request.hostTools;
    setup.runHostTool = request.runHostTool;
    if (m_skills && !acc.executable.isEmpty())
        setup.skillsRoot = m_skills(request.workingDirectory);
    if (request.permissionMode == QLatin1String("plan"))
        setup.instructions.prepend(QStringLiteral(
            "Plan mode: do not change files or run commands that change anything. Read what "
            "you need, then answer with a concrete step-by-step plan for the user to "
            "approve.\n\n"));
    // The effort this model takes: the requested one, else the nearest lower level it has.
    for (const ModelInfo &m : models()) {
        if (m.id != request.model || !m.supportsEffort || request.effort.isEmpty())
            continue;
        static const QStringList order{QStringLiteral("minimal"), QStringLiteral("low"),
                                       QStringLiteral("medium"),  QStringLiteral("high"),
                                       QStringLiteral("xhigh"),   QStringLiteral("max"),
                                       QStringLiteral("ultra")};
        qsizetype i = order.indexOf(request.effort);
        while (i >= 0 && !m.effortLevels.contains(order[i]))
            --i;
        setup.effort = i >= 0 ? order[i] : QString();
    }

    auto set = m_set;
    const QJsonArray messages = request.messages;
    auto onOutcome = [set, key, messages, resume](bool ok, const QString &thread,
                                                  const QJsonArray &content, bool sawOutput) {
        if (!set)
            return;
        if (ok && !thread.isEmpty()) {
            QJsonArray after = messages;
            after.append(QJsonObject{{"role", "assistant"}, {"content", content}});
            set(key,
                thread + QLatin1Char(' ') + claudecli::Provider::historyKey(after, after.size()));
        } else if (resume && !sawOutput) {
            set(key, QString()); // the thread could not be resumed: start over next time
        }
    };
    auto *s = new Stream(std::move(setup), m_limitSink, onOutcome, parent);
    QTimer::singleShot(0, s, &Stream::start);
    return s;
}

void Provider::testConnection(std::function<void(bool, QString)> done)
{
    done(isConfigured(),
         isConfigured() ? QObject::tr("Signed in") : QObject::tr("No signed-in account"));
}

} // namespace skyrix::codexcli
