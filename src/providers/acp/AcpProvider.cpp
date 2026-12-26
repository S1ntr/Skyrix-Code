#include "providers/acp/AcpProvider.h"

#include "platform/ProcessTree.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>

#include "core/EditPatch.h"
#include "core/TextDiff.h"
#include "core/ToolLabels.h"
#include "providers/claude_cli/ClaudeCliProvider.h"
#include "providers/claude_cli/PermissionBridge.h"

namespace skyrix::acp {

namespace {

constexpr int kMaxResult = 20000;

QJsonObject initializeParams()
{
    // Skyrix gives the agent no file system or terminal of its own: it uses its own tools.
    return {{"protocolVersion", 1},
            {"clientCapabilities",
             QJsonObject{{"fs", QJsonObject{{"readTextFile", false}, {"writeTextFile", false}}},
                         {"terminal", false}}},
            {"clientInfo", QJsonObject{{"name", "skyrix-code"}, {"version", "1"}}}};
}

QString contentText(const QJsonValue &v)
{
    const QJsonObject c = v.toObject();
    if (c.value("type").toString() == QLatin1String("text"))
        return c.value("text").toString();
    if (c.value("type").toString() == QLatin1String("resource"))
        return c.value("resource").toObject().value("text").toString();
    return {};
}

// Dev: SKYRIX_ACP_TRACE=<file> appends every line (conversation content, no credentials).
void trace(const QByteArray &line)
{
    static const QString path = qEnvironmentVariable("SKYRIX_ACP_TRACE");
    if (path.isEmpty())
        return;
    QFile f(path);
    if (f.open(QIODevice::Append))
        f.write(line + '\n');
}

} // namespace

AgentSpec AgentSpec::gemini()
{
    return {QStringLiteral("gemini"),
            QStringLiteral("gemini-subscription"),
            QStringLiteral("Gemini"),
            QStringLiteral("sub:gemini:"),
            {QStringLiteral("--acp")}};
}

AgentSpec AgentSpec::opencode()
{
    return {QStringLiteral("opencode"),
            QStringLiteral("opencode-subscription"),
            QStringLiteral("OpenCode"),
            QStringLiteral("sub:opencode:"),
            {QStringLiteral("acp")}};
}

AgentSpec AgentSpec::antigravity()
{
    AgentSpec s{QStringLiteral("antigravity"),
                QStringLiteral("antigravity-subscription"),
                QStringLiteral("Antigravity"),
                QStringLiteral("sub:antigravity:"),
                {QStringLiteral("acp")}};
    s.homeArg = QStringLiteral("--gemini-dir");
    return s;
}

QStringList AgentSpec::argsFor(const QString &configDir) const
{
    QStringList out = args;
    if (!homeArg.isEmpty() && !configDir.isEmpty())
        out << homeArg << QDir::toNativeSeparators(configDir + QStringLiteral("/.gemini"));
    return out;
}

QString planFrom(const QJsonObject &sessionResult)
{
    const QJsonObject tier = sessionResult.value("_meta")
                                 .toObject()
                                 .value("antigravity")
                                 .toObject()
                                 .value("tier")
                                 .toObject();
    const QString id = tier.value("id").toString();
    if (id == QLatin1String("free-tier"))
        return QStringLiteral("free");
    return tier.value("name").toString(id);
}

QJsonArray modelOptions(const QJsonArray &configOptions)
{
    QJsonArray out;
    QJsonArray efforts;
    for (const auto &v : configOptions) {
        const QJsonObject o = v.toObject();
        if (o.value("category").toString() == QLatin1String("thought_level")) {
            for (const auto &opt : o.value("options").toArray())
                efforts.append(opt.toObject().value("value"));
            continue;
        }
        if (!out.isEmpty() || (o.value("category").toString() != QLatin1String("model") &&
                               o.value("id").toString() != QLatin1String("model")))
            continue;
        for (const auto &opt : o.value("options").toArray()) {
            const QJsonObject x = opt.toObject();
            if (x.contains("options")) // a group
                for (const auto &g : x.value("options").toArray())
                    out.append(g);
            else
                out.append(x);
        }
    }
    if (!efforts.isEmpty())
        for (auto &&v : out) {
            QJsonObject o = v.toObject();
            o.insert("efforts", efforts);
            v = o;
        }
    return out;
}

QList<ModelInfo> modelsFrom(const QJsonArray &options, const AgentSpec &spec, const QString &plan)
{
    QList<ModelInfo> out;
    for (const auto &v : options) {
        const QJsonObject o = v.toObject();
        const QString value = o.value("value").toString();
        if (value.isEmpty())
            continue;
        ModelInfo m;
        m.id = spec.prefix + value;
        m.provider = spec.providerId;
        m.displayName = o.value("name").toString(value);
        for (const auto &e : o.value("efforts").toArray())
            m.effortLevels << e.toString();
        m.supportsEffort = !m.effortLevels.isEmpty();
        // OpenCode: which plan a model comes with, said next to its name (its own provider
        // prefix stays off the name).
        if (spec.service == QLatin1String("opencode")) {
            const QString slug = value.section(QLatin1Char('/'), 0, 0);
            QString name = m.displayName;
            const bool own =
                slug == QLatin1String("opencode") || slug == QLatin1String("opencode-go");
            if (own && name.startsWith(slug + QLatin1Char('/')))
                name = name.mid(slug.size() + 1);
            if (slug == QLatin1String("opencode-go")) {
                m.note = QStringLiteral("Go");
            } else if (slug == QLatin1String("opencode")) {
                // Without an account OpenCode lists only its free models (Big Pickle has no
                // "Free" in its name).
                const bool free = plan == QLatin1String("free") ||
                                  value.endsWith(QLatin1String("-free")) ||
                                  name.endsWith(QLatin1String(" Free"));
                m.note = free ? QStringLiteral("Free") : QStringLiteral("Zen");
                if (name.endsWith(QLatin1String(" Free")))
                    name.chop(5);
            }
            m.displayName = name;
        }
        out << m;
    }
    return out;
}

Usage usageFrom(const QJsonObject &promptResult)
{
    const QJsonObject meta = promptResult.value("_meta").toObject();
    QJsonObject u = promptResult.value("usage").toObject();
    if (u.isEmpty())
        u = meta.value("antigravity").toObject().value("turnUsage").toObject();
    Usage out;
    if (u.isEmpty()) {
        const QJsonObject q = meta.value("quota").toObject().value("token_count").toObject();
        out.inputTokens = q.value("input_tokens").toInteger();
        out.outputTokens = q.value("output_tokens").toInteger();
        return out;
    }
    out.inputTokens = u.value("inputTokens").toInteger();
    out.outputTokens = u.value("outputTokens").toInteger();
    out.cacheReadTokens = u.value("cachedReadTokens").toInteger();
    out.cacheWriteTokens = u.value("cachedWriteTokens").toInteger();
    const qint64 thought = u.value("thoughtTokens").toInteger();
    if (u.value("totalTokens").toInteger() == out.inputTokens + out.outputTokens) {
        // The input includes the cached part and the output the thinking.
        out.inputTokens =
            std::max<qint64>(0, out.inputTokens - out.cacheReadTokens - out.cacheWriteTokens);
    } else {
        out.outputTokens += thought;
    }
    return out;
}

QString decide(const QString &mode, const QString &kind)
{
    const bool reads = kind == QLatin1String("read") || kind == QLatin1String("search") ||
                       kind == QLatin1String("fetch") || kind == QLatin1String("think");
    const bool edits = kind == QLatin1String("edit") || kind == QLatin1String("delete") ||
                       kind == QLatin1String("move");
    if (mode == QLatin1String("full"))
        return QStringLiteral("allow");
    if (reads)
        return QStringLiteral("allow");
    if (mode == QLatin1String("plan"))
        return QStringLiteral("reject"); // planning changes nothing
    if (mode == QLatin1String("auto") && edits)
        return QStringLiteral("allow");
    return QStringLiteral("ask");
}

// --- Decoder -----------------------------------------------------------------------

QString Decoder::relative(const QString &path) const
{
    if (m_root.isEmpty() || path.isEmpty())
        return path;
    const QString rel = QDir(m_root).relativeFilePath(path);
    return rel.startsWith(QLatin1String("..")) || QDir::isAbsolutePath(rel) ? path : rel;
}

Decoder::Tool Decoder::tool(const QJsonObject &call) const
{
    Tool t;
    t.kind = call.value("kind").toString(QStringLiteral("other"));
    const QString title = call.value("title").toString();
    const QJsonObject raw = call.value("rawInput").toObject();
    const QJsonArray locations = call.value("locations").toArray();
    const QString firstPath =
        locations.isEmpty() ? QString() : locations.first().toObject().value("path").toString();
    // An MCP tool some agents (Antigravity) report as a command titled "MCP Tool <name>":
    // shown as that tool with its own input, like a CLI's mcp__server__tool.
    static const QRegularExpression mcpTitle(QStringLiteral(R"(^MCP Tool:?\s+([\w.-]+)\s*$)"),
                                             QRegularExpression::CaseInsensitiveOption);
    // Newer Antigravity wraps it: {"ServerName", "ToolName", "Arguments"} → mcp__server__tool.
    if (QJsonObject input = raw; unwrapMcpCall(&t.name, &input)) {
        t.input = std::move(input);
        return t;
    }
    if (const auto m = mcpTitle.match(title); m.hasMatch() && !raw.contains("command")) {
        t.name = m.captured(1);
        t.input = raw;
        return t;
    }
    if (t.kind == QLatin1String("execute")) {
        t.name = QStringLiteral("shell");
        QString command = raw.value("command").toString();
        if (raw.value("command").isArray()) {
            QStringList parts;
            for (const auto &p : raw.value("command").toArray())
                parts << p.toString();
            command = parts.join(QLatin1Char(' '));
        }
        t.input = {{"command", command.isEmpty() ? title : command}, {"description", title}};
    } else if (t.kind == QLatin1String("edit") || t.kind == QLatin1String("delete") ||
               t.kind == QLatin1String("move")) {
        t.name = QStringLiteral("apply_patch");
        QStringList diff, paths;
        QJsonArray patch; // what changed, shown as code (core/EditPatch)
        QJsonArray content = call.value("content").toArray();
        int files = 0;
        for (const auto &v : content)
            files += v.toObject().value("type").toString() == QLatin1String("diff") ? 1 : 0;
        if (files == 0) {
            // No diff yet (OpenCode sends it only when the edit is done): the call's own input,
            // {filePath, oldString, newString} or a write's {filePath, content}.
            auto field = [&raw](std::initializer_list<const char *> keys) -> QJsonValue {
                for (const char *k : keys)
                    if (raw.value(QLatin1String(k)).isString())
                        return raw.value(QLatin1String(k));
                return {};
            };
            const QJsonValue path = field({"filePath", "file_path", "path"});
            const QJsonValue oldText = field({"oldString", "old_string"});
            const QJsonValue newText = field({"newString", "new_string", "content"});
            if (newText.isString() && (path.isString() || !firstPath.isEmpty()))
                content.append(QJsonObject{{"type", "diff"},
                                           {"path", path.toString(firstPath)},
                                           {"oldText", oldText.toString()},
                                           {"newText", newText.toString()}});
        }
        files = 0;
        for (const auto &v : content)
            files += v.toObject().value("type").toString() == QLatin1String("diff") ? 1 : 0;
        for (const auto &v : content) {
            const QJsonObject c = v.toObject();
            if (c.value("type").toString() != QLatin1String("diff"))
                continue;
            paths << relative(c.value("path").toString());
            for (const DiffHunk &h :
                 diffHunks(c.value("oldText").toString(), c.value("newText").toString(), 0))
                for (const QString &line : h.display)
                    diff << line.left(1) + line.mid(2); // "- old" → "-old"
            for (const auto &h :
                 editPatch(c.value("oldText").toString(), c.value("newText").toString())) {
                QJsonObject hunk = h.toObject();
                if (files > 1)
                    hunk.insert("file", paths.last());
                patch.append(hunk);
            }
        }
        if (paths.isEmpty() && !firstPath.isEmpty())
            paths << relative(firstPath);
        t.input = {{"file_path", paths.size() == 1 ? paths.first()
                                 : paths.isEmpty()
                                     ? title
                                     : QObject::tr("%n files", "", int(paths.size()))},
                   {"diff", diff.join(QLatin1Char('\n'))},
                   {"patch", patch}};
    } else if (t.kind == QLatin1String("read")) {
        t.name = QStringLiteral("read_file");
        t.input = {{"file_path", firstPath.isEmpty() ? title : relative(firstPath)}};
    } else if (t.kind == QLatin1String("search")) {
        t.name = QStringLiteral("grep");
        t.input = {{"pattern", raw.value("pattern").toString(raw.value("query").toString(title))}};
    } else if (t.kind == QLatin1String("fetch")) {
        t.name = raw.contains("url") ? QStringLiteral("web_fetch") : QStringLiteral("web_search");
        t.input = raw.contains("url") ? QJsonObject{{"url", raw.value("url")}}
                                      : QJsonObject{{"query", raw.value("query").toString(title)}};
    } else {
        // The agent's own name for it when it gives one; the title says what it does.
        t.name = call.value("name").toString(QStringLiteral("tool"));
        t.input = raw;
        t.input.insert("description", title);
    }
    return t;
}

void Decoder::closeText(QList<AgentEvent> &out)
{
    if (m_openKind.isEmpty())
        return;
    AgentEvent e;
    e.type = AgentEvent::Type::BlockStop;
    e.blockIndex = m_openIndex;
    e.blockKind = m_openKind;
    out << e;
    m_openKind.clear();
    m_openIndex = -1;
}

QList<AgentEvent> Decoder::consume(const QJsonObject &update)
{
    QList<AgentEvent> out;
    if (m_finished)
        return out;
    if (!m_started) {
        m_started = true;
        AgentEvent e;
        e.type = AgentEvent::Type::MessageStart;
        out << e;
    }
    const QString kind = update.value("sessionUpdate").toString();
    if (kind == QLatin1String("agent_message_chunk") ||
        kind == QLatin1String("agent_thought_chunk")) {
        const QString block = kind == QLatin1String("agent_message_chunk")
                                  ? QStringLiteral("text")
                                  : QStringLiteral("thinking");
        const QString text = contentText(update.value("content"));
        if (text.isEmpty())
            return out;
        if (m_openKind != block) {
            closeText(out);
            m_openKind = block;
            m_openIndex = m_nextBlock++;
            m_blocks.append(QJsonObject{{"type", block}, {block, QString()}});
            AgentEvent s;
            s.type = AgentEvent::Type::BlockStart;
            s.blockIndex = m_openIndex;
            s.blockKind = block;
            out << s;
        }
        QJsonObject b = m_blocks.last().toObject();
        b.insert(block, b.value(block).toString() + text);
        m_blocks[m_blocks.size() - 1] = b;
        AgentEvent d;
        d.type = block == QLatin1String("text") ? AgentEvent::Type::TextDelta
                                                : AgentEvent::Type::ThinkingDelta;
        d.blockIndex = m_openIndex;
        d.text = text;
        out << d;
        return out;
    }
    if (kind == QLatin1String("tool_call") || kind == QLatin1String("tool_call_update")) {
        const QString id = update.value("toolCallId").toString();
        QJsonObject state = m_toolState.value(id);
        for (auto it = update.begin(); it != update.end(); ++it)
            if (!it.value().isNull())
                state.insert(it.key(), it.value());
        m_toolState.insert(id, state);
        const Tool t = tool(state);
        if (t.kind == QLatin1String("think") || t.kind == QLatin1String("switch_mode"))
            return out; // the agent's own bookkeeping, nothing to show
        const Tool told = m_tools.value(id);
        m_tools.insert(id, t);
        if (m_toolBlock.contains(id) && (told.name != t.name || told.input != t.input)) {
            // Announced before its input was known (OpenCode: a pending "edit" with nothing
            // in it): told again, so the row shows the file and the lines it changed.
            AgentEvent e;
            e.type = AgentEvent::Type::BlockStop;
            e.blockKind = QStringLiteral("tool_use");
            e.toolId = id;
            e.toolName = t.name;
            e.input = t.input;
            out << e;
        }
        if (!m_toolBlock.contains(id)) {
            closeText(out);
            m_toolBlock.insert(id, int(m_blocks.size()));
            m_blocks.append(QJsonObject{{"type", "skyrix_tool"},
                                        {"id", id},
                                        {"name", t.name},
                                        {"input", t.input},
                                        {"result", QString()},
                                        {"is_error", false}});
            AgentEvent e;
            e.type = AgentEvent::Type::BlockStop;
            e.blockKind = QStringLiteral("tool_use");
            e.toolId = id;
            e.toolName = t.name;
            e.input = t.input;
            out << e;
        }
        const QString status = state.value("status").toString();
        const bool finished =
            status == QLatin1String("completed") || status == QLatin1String("failed");
        QStringList parts;
        for (const auto &v : state.value("content").toArray()) {
            const QJsonObject c = v.toObject();
            if (c.value("type").toString() == QLatin1String("content"))
                parts << contentText(c.value("content"));
            else if (c.value("type").toString() == QLatin1String("diff"))
                parts << QObject::tr("Changed %1").arg(relative(c.value("path").toString()));
        }
        if (parts.isEmpty()) {
            const QJsonValue raw = state.value("rawOutput");
            parts << (raw.isString() ? raw.toString()
                                     : raw.toObject().value("output").toString(
                                           raw.toObject().value("content").toString()));
        }
        const QString text = parts.join(QLatin1Char('\n')).trimmed();
        if (!finished) {
            // Still running: what it printed so far (each update carries all of it).
            if (!text.isEmpty() && text != m_liveOutput.value(id)) {
                m_liveOutput.insert(id, text);
                AgentEvent e;
                e.type = AgentEvent::Type::ToolOutput;
                e.toolId = id;
                e.text = text;
                e.replace = true;
                out << e;
            }
            return out;
        }
        m_liveOutput.remove(id);
        const bool isError = status == QLatin1String("failed");
        QJsonObject b = m_blocks[m_toolBlock.value(id)].toObject();
        b.insert("input", t.input);
        b.insert("result", text.left(kMaxResult));
        b.insert("is_error", isError);
        m_blocks[m_toolBlock.value(id)] = b;
        if (m_toolState.value(id).value("skyrix_done").toBool())
            return out;
        state.insert("skyrix_done", true);
        m_toolState.insert(id, state);
        AgentEvent e;
        e.type = AgentEvent::Type::ToolResult;
        e.toolId = id;
        e.text = text;
        e.isError = isError;
        out << e;
        return out;
    }
    if (kind == QLatin1String("usage_update")) {
        AgentEvent c;
        c.type = AgentEvent::Type::ContextUpdate;
        c.usage.inputTokens = update.value("used").toInteger();
        c.contextWindow = update.value("size").toInteger();
        out << c;
    }
    return out; // plans, commands, modes: nothing in the transcript
}

QList<AgentEvent> Decoder::finish(const QString &stopReason)
{
    QList<AgentEvent> out;
    if (m_finished)
        return out;
    closeText(out);
    m_finished = true;
    if (stopReason == QLatin1String("cancelled") || stopReason == QLatin1String("refusal")) {
        m_failed = true;
        AgentEvent e;
        e.type = AgentEvent::Type::Error;
        e.errorType = stopReason;
        e.text = stopReason == QLatin1String("refusal")
                     ? QObject::tr("The model declined to answer.")
                     : QObject::tr("The turn was stopped.");
        out << e;
        return out;
    }
    AgentEvent e;
    e.type = AgentEvent::Type::MessageStop;
    e.stopReason =
        stopReason == QLatin1String("max_tokens") ? stopReason : QStringLiteral("end_turn");
    out << e;
    return out;
}

QJsonArray Decoder::assistantContent() const
{
    QJsonArray out;
    for (const auto &v : m_blocks) {
        const QJsonObject b = v.toObject();
        const QString type = b.value("type").toString();
        if ((type == QLatin1String("text") || type == QLatin1String("thinking")) &&
            b.value(type).toString().isEmpty())
            continue;
        out.append(b);
    }
    return out;
}

// --- Stream ------------------------------------------------------------------------

Stream::Stream(Setup setup,
               std::function<void(bool, const QString &, const QJsonArray &, bool)> outcomeSink,
               QObject *parent)
    : ProviderStream(parent), m_setup(std::move(setup)), m_outcomeSink(std::move(outcomeSink)),
      m_cli(new claudecli::CliProcess(this)), m_proc(&m_cli->proc), m_decoder(m_setup.workingDir)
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
            err = tr("%1 exited (code %2) before finishing the turn.")
                      .arg(m_setup.spec.displayName)
                      .arg(code);
        fail(QStringLiteral("cli_error"), err.right(1500));
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            fail(QStringLiteral("cli_missing"),
                 tr("Could not start %1: %2").arg(m_setup.spec.displayName, m_proc->errorString()));
    });
}

Stream::~Stream()
{
    m_proc->closeWriteChannel();
    m_cli->release(m_done ? 3000 : 0);
}

void Stream::start()
{
    if (m_done)
        return; // stopped before it began
    if (!m_setup.account.signedIn || m_setup.account.executable.isEmpty()) {
        fail(QStringLiteral("authentication_error"),
             tr("No signed-in %1 account. Add one in Settings → Subscriptions.")
                 .arg(m_setup.spec.displayName));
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
    m_proc->start(m_setup.account.executable, m_setup.spec.args);
    m_initId = request(QStringLiteral("initialize"), initializeParams());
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

QJsonArray Stream::mcpServers() const
{
    // Over HTTP, when the agent takes HTTP servers.
    if (!m_bridge || !m_caps.value("mcpCapabilities").toObject().value("http").toBool())
        return {};
    return {QJsonObject{
        {"type", "http"}, {"name", "skyrix"}, {"url", m_bridge->url()}, {"headers", QJsonArray()}}};
}

void Stream::openSession()
{
    const QJsonObject sessionCaps = m_caps.value("sessionCapabilities").toObject();
    const QString cwd = QDir::toNativeSeparators(m_setup.workingDir);
    if (!m_setup.sessionId.isEmpty() && sessionCaps.contains("resume")) {
        m_resumed = true;
        m_sessionReq =
            request(QStringLiteral("session/resume"),
                    {{"sessionId", m_setup.sessionId}, {"cwd", cwd}, {"mcpServers", mcpServers()}});
    } else if (!m_setup.sessionId.isEmpty() && m_caps.value("loadSession").toBool()) {
        m_resumed = true;
        m_loading = true; // the history it replays is not this turn's
        m_sessionReq =
            request(QStringLiteral("session/load"),
                    {{"sessionId", m_setup.sessionId}, {"cwd", cwd}, {"mcpServers", mcpServers()}});
    } else {
        m_sessionReq =
            request(QStringLiteral("session/new"), {{"cwd", cwd}, {"mcpServers", mcpServers()}});
    }
}

void Stream::afterSession(const QJsonObject &result)
{
    if (m_sessionId.isEmpty())
        m_sessionId = result.value("sessionId").toString(m_setup.sessionId);
    // The model the user picked, when the session runs another one.
    const QJsonArray options = result.value("configOptions").toArray();
    for (const auto &v : options) {
        const QJsonObject o = v.toObject();
        if (o.value("category").toString() != QLatin1String("model") || m_setup.model.isEmpty() ||
            o.value("currentValue").toString() == m_setup.model)
            continue;
        m_modelReq = request(QStringLiteral("session/set_config_option"),
                             {{"sessionId", m_sessionId},
                              {"configId", o.value("id").toString()},
                              {"value", m_setup.model}});
        return;
    }
    // The thinking level the user picked, when the session runs another one.
    for (const auto &v : options) {
        const QJsonObject o = v.toObject();
        if (o.value("category").toString() != QLatin1String("thought_level") ||
            m_setup.effort.isEmpty() || o.value("currentValue").toString() == m_setup.effort)
            continue;
        m_effortReq = request(QStringLiteral("session/set_config_option"),
                              {{"sessionId", m_sessionId},
                               {"configId", o.value("id").toString()},
                               {"value", m_setup.effort}});
        return;
    }
    // Plan mode: the agent's own plan mode, when it has one by that name.
    if (m_setup.mode == QLatin1String("plan"))
        for (const auto &v : result.value("modes").toObject().value("availableModes").toArray())
            if (v.toObject().value("id").toString() == QLatin1String("plan")) {
                m_modeReq = request(QStringLiteral("session/set_mode"),
                                    {{"sessionId", m_sessionId}, {"modeId", "plan"}});
                return;
            }
    prompt();
}

void Stream::prompt()
{
    m_promptReq =
        request(QStringLiteral("session/prompt"),
                {{"sessionId", m_sessionId},
                 {"prompt", QJsonArray{QJsonObject{{"type", "text"}, {"text", m_setup.prompt}}}}});
}

void Stream::onMessage(const QJsonObject &m)
{
    const bool hasId = m.contains("id");
    const QString method = m.value("method").toString();
    if (hasId && !method.isEmpty())
        return onServerRequest(m);
    if (hasId) {
        const qint64 id = m.value("id").toInteger(-1);
        const QString error = m.value("error").toObject().value("message").toString();
        const QJsonObject result = m.value("result").toObject();
        if (id == m_initId) {
            if (!error.isEmpty())
                return fail(QStringLiteral("cli_error"), error);
            m_caps = result.value("agentCapabilities").toObject();
            openSession();
        } else if (id == m_sessionReq) {
            m_loading = false;
            if (!error.isEmpty()) {
                const bool auth = error.contains(QLatin1String("auth"), Qt::CaseInsensitive) ||
                                  error.contains(QLatin1String("key"), Qt::CaseInsensitive) ||
                                  error.contains(QLatin1String("login"), Qt::CaseInsensitive);
                return fail(auth ? QStringLiteral("authentication_error")
                                 : QStringLiteral("cli_error"),
                            error);
            }
            m_session = result;
            afterSession(result);
        } else if (id == m_modelReq) {
            if (!error.isEmpty())
                return fail(QStringLiteral("cli_error"), error);
            m_modelReq = -1;
            m_setup.model.clear(); // set: on to the mode and the prompt
            afterSession(m_session);
        } else if (id == m_effortReq) {
            m_effortReq = -1;
            m_setup.effort.clear(); // set, or refused (its default then): on to the prompt
            afterSession(m_session);
        } else if (id == m_modeReq) {
            prompt(); // without its plan mode the permission answers still keep it read-only
        } else if (id == m_promptReq) {
            if (!error.isEmpty())
                return fail(QStringLiteral("cli_error"), error);
            const Usage used = usageFrom(result);
            for (AgentEvent e : m_decoder.finish(result.value("stopReason").toString())) {
                if (e.type == AgentEvent::Type::MessageStop)
                    e.usage = used;
                emit event(e);
            }
            if (m_decoder.failed()) { // stopped or refused: spent as well
                AgentEvent e;
                e.type = AgentEvent::Type::UsageUpdate;
                e.usage = used;
                emit event(e);
            }
            finishOnce(!m_decoder.failed(), result.value("stopReason").toString());
        }
        return;
    }
    if (method == QLatin1String("session/update") && !m_loading) {
        m_sawOutput = true;
        for (const AgentEvent &e :
             m_decoder.consume(m.value("params").toObject().value("update").toObject()))
            emit event(e);
    }
}

void Stream::respondPermission(const QJsonValue &rpcId, const QJsonArray &options, bool allow)
{
    // The once-only choice of the kind asked for; any allowing or rejecting one otherwise.
    QString pick;
    for (const char *want :
         allow ? std::initializer_list<const char *>{"allow_once", "allow_always"}
               : std::initializer_list<const char *>{"reject_once", "reject_always"}) {
        for (const auto &v : options)
            if (v.toObject().value("kind").toString() == QLatin1String(want)) {
                pick = v.toObject().value("optionId").toString();
                break;
            }
        if (!pick.isEmpty())
            break;
    }
    const QJsonObject outcome = pick.isEmpty()
                                    ? QJsonObject{{"outcome", "cancelled"}}
                                    : QJsonObject{{"outcome", "selected"}, {"optionId", pick}};
    send({{"id", rpcId}, {"result", QJsonObject{{"outcome", outcome}}}});
}

void Stream::onServerRequest(const QJsonObject &m)
{
    const QString method = m.value("method").toString();
    const QJsonObject p = m.value("params").toObject();
    const QJsonValue rpcId = m.value("id");
    if (method != QLatin1String("session/request_permission")) {
        // No file system or terminal was offered.
        send(
            {{"id", rpcId},
             {"error", QJsonObject{{"code", -32601}, {"message", "Not supported by the client"}}}});
        return;
    }
    const QJsonObject call = p.value("toolCall").toObject();
    Decoder::Tool t = m_decoder.knownTool(call.value("toolCallId").toString());
    if (t.name.isEmpty() || call.contains("kind"))
        t = m_decoder.tool(call);
    const QJsonArray options = p.value("options").toArray();
    const QString answer = decide(m_setup.mode, t.kind);
    if (answer != QLatin1String("ask"))
        return respondPermission(rpcId, options, answer == QLatin1String("allow"));
    const QString key = QStringLiteral("acp-") + QString::number(rpcId.toInteger());
    m_pending.insert(key, QJsonObject{{"id", rpcId}, {"options", options}});
    AgentEvent e;
    e.type = AgentEvent::Type::PermissionRequest;
    e.toolId = key;
    e.toolName = t.name;
    e.input = t.input;
    emit event(e);
}

void Stream::answerPermission(const QString &requestId, bool allow, const QString &message)
{
    Q_UNUSED(message);
    if (!m_pending.contains(requestId))
        return;
    const QJsonObject r = m_pending.take(requestId);
    respondPermission(r.value("id"), r.value("options").toArray(), allow);
}

void Stream::cancel()
{
    if (m_done)
        return;
    if (!m_sessionId.isEmpty())
        send({{"method", "session/cancel"}, {"params", QJsonObject{{"sessionId", m_sessionId}}}});
    for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it)
        send({{"id", it->value("id")},
              {"result", QJsonObject{{"outcome", QJsonObject{{"outcome", "cancelled"}}}}}});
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
    finishOnce(false, {});
}

void Stream::finishOnce(bool ok, const QString &stopReason)
{
    if (m_done)
        return;
    m_done = true;
    for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it)
        send({{"id", it->value("id")},
              {"result", QJsonObject{{"outcome", QJsonObject{{"outcome", "cancelled"}}}}}});
    m_pending.clear();
    const QJsonArray content = ok ? m_decoder.assistantContent() : QJsonArray();
    if (m_outcomeSink)
        m_outcomeSink(ok, m_sessionId, content, m_sawOutput || !m_resumed);
    emit finished(ok, content,
                  ok ? (stopReason.isEmpty() ? QStringLiteral("end_turn") : stopReason)
                     : QString());
}

// --- InfoRequest -------------------------------------------------------------------

InfoRequest::InfoRequest(AgentSpec spec, QString executable, QProcessEnvironment env, QString cwd,
                         QObject *parent)
    : QObject(parent), m_spec(std::move(spec)), m_executable(std::move(executable)),
      m_cwd(std::move(cwd))
{
    m_process->setProcessEnvironment(env);
    m_process->setWorkingDirectory(m_cwd);
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(45000);
    connect(&m_timeout, &QTimer::timeout, this, [this] { done(false, tr("No answer in time.")); });
    m_settle.setSingleShot(true);
    m_settle.setInterval(2500);
    connect(&m_settle, &QTimer::timeout, this, [this] {
        if (!m_done)
            closeSession();
    });
    connect(m_process, &QProcess::readyReadStandardOutput, this, &InfoRequest::onReadyRead);
    connect(m_process, &QProcess::finished, this, [this] { done(!m_models.isEmpty()); });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            done(false, m_process->errorString());
    });
}

InfoRequest::~InfoRequest()
{
    releaseProcess(m_process); // never waits on the UI thread
}

void InfoRequest::start()
{
    m_timeout.start();
    m_process->start(m_executable, m_spec.args);
    send({{"id", 1}, {"method", "initialize"}, {"params", initializeParams()}});
}

void InfoRequest::send(const QJsonObject &message)
{
    QJsonObject m = message;
    m.insert("jsonrpc", "2.0");
    m_process->write(QJsonDocument(m).toJson(QJsonDocument::Compact) + '\n');
}

void InfoRequest::onReadyRead()
{
    m_buffer += m_process->readAllStandardOutput();
    qsizetype nl;
    while ((nl = m_buffer.indexOf('\n')) >= 0 && !m_done) {
        const QJsonObject m = QJsonDocument::fromJson(m_buffer.left(nl)).object();
        m_buffer.remove(0, nl + 1);
        if (m.contains("method") && m.contains("id")) { // a request: nothing is offered
            send({{"id", m.value("id")},
                  {"error", QJsonObject{{"code", -32601}, {"message", "Not supported"}}}});
            continue;
        }
        if (m.value("method").toString() == QLatin1String("session/update")) {
            const QJsonObject p = m.value("params").toObject();
            const QJsonObject u = p.value("update").toObject();
            const QString kind = u.value("sessionUpdate").toString();
            if (!m_settle.isActive() || p.value("sessionId").toString() != m_sessionId)
                continue;
            if (kind == QLatin1String("config_option_update")) {
                const QJsonArray models = modelOptions(u.value("configOptions").toArray());
                if (!models.isEmpty())
                    m_models = models;
                if (m_spec.service != QLatin1String("antigravity")) { // it has more to tell
                    m_settle.stop();
                    closeSession();
                }
            } else if (kind == QLatin1String("available_commands_update")) {
                // Only an agent that lists the command: another would send it to the model.
                for (const auto &c : u.value("availableCommands").toArray())
                    if (m_spec.service == QLatin1String("antigravity") &&
                        c.toObject().value("name").toString() == QLatin1String("usage"))
                        askUsage();
            } else if (kind == QLatin1String("agent_message_chunk") && m_usageAsked) {
                m_usageText += contentText(u.value("content"));
            }
            continue;
        }
        const int id = m.value("id").toInt(-1);
        const QString error = m.value("error").toObject().value("message").toString();
        if (id == 1) {
            if (!error.isEmpty())
                return done(false, error);
            m_caps = m.value("result").toObject().value("agentCapabilities").toObject();
            send({{"id", 2},
                  {"method", "session/new"},
                  {"params", QJsonObject{{"cwd", QDir::toNativeSeparators(m_cwd)},
                                         {"mcpServers", QJsonArray()}}}});
        } else if (id == 2) {
            if (!error.isEmpty()) {
                // ACP's "auth_required" (-32000), or an agent that says so in words.
                m_authRequired = m.value("error").toObject().value("code").toInt() == -32000 ||
                                 error.contains(QLatin1String("auth"), Qt::CaseInsensitive) ||
                                 error.contains(QLatin1String("login"), Qt::CaseInsensitive) ||
                                 error.contains(QLatin1String("sign in"), Qt::CaseInsensitive);
                return done(false, error);
            }
            const QJsonObject r = m.value("result").toObject();
            m_plan = planFrom(r);
            m_models = modelOptions(r.value("configOptions").toArray());
            // An agent without a model selector runs its own default model.
            if (m_models.isEmpty())
                m_models.append(QJsonObject{{"value", "default"}, {"name", m_spec.displayName}});
            // OpenCode answers with the list it has cached and corrects it a moment later
            // (config_option_update) once it has the current one: the probe waits for that
            // before the session goes.
            m_sessionId = r.value("sessionId").toString();
            m_settle.start();
        } else if (id == 3) {
            return done(true);
        } else if (id == 4 && m_settle.isActive()) {
            m_limits = limitsFromUsageText(m_usageText);
            m_settle.stop();
            closeSession();
        }
    }
}

void InfoRequest::askUsage()
{
    if (std::exchange(m_usageAsked, true))
        return;
    m_settle.start(10000); // without an answer the session closes all the same
    send(
        {{"id", 4},
         {"method", "session/prompt"},
         {"params",
          QJsonObject{{"sessionId", m_sessionId},
                      {"prompt", QJsonArray{QJsonObject{{"type", "text"}, {"text", "/usage"}}}}}}});
}

void InfoRequest::closeSession()
{
    // The probe's session goes again (nothing was said in it).
    const QJsonObject caps = m_caps.value("sessionCapabilities").toObject();
    if (caps.contains("delete") && !m_sessionId.isEmpty())
        send({{"id", 3},
              {"method", "session/delete"},
              {"params", QJsonObject{{"sessionId", m_sessionId}}}});
    else if (caps.contains("close") && !m_sessionId.isEmpty())
        send({{"id", 3},
              {"method", "session/close"},
              {"params", QJsonObject{{"sessionId", m_sessionId}}}});
    else
        done(true);
}

void InfoRequest::done(bool ok, const QString &error)
{
    if (m_done)
        return;
    m_done = true;
    m_timeout.stop();
    m_settle.stop();
    m_process->closeWriteChannel();
    emit finished(ok, m_models, error);
}

// --- Provider ----------------------------------------------------------------------

QList<ModelInfo> Provider::models() const
{
    if (!isConfigured())
        return {};
    const AccountRef acc = m_account();
    if (acc.models.isEmpty())
        return {};
    if (const QString key = acc.plan + QLatin1Char('\n') + acc.models; key != m_modelsKey) {
        m_modelsKey = key;
        m_models =
            modelsFrom(QJsonDocument::fromJson(acc.models.toUtf8()).array(), m_spec, acc.plan);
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
    // The agent's session of this conversation, "<session id> <history key>": continued only
    // while Skyrix's history is what it saw.
    const QString key = QStringLiteral("%1:%2:%3").arg(m_spec.service, acc.id, request.sessionKey);
    const QStringList stored =
        (m_get ? m_get(key) : QString()).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const qsizetype before = request.messages.size() - 1;
    const bool resume = stored.size() == 2 && before > 0 &&
                        stored[1] == claudecli::Provider::historyKey(request.messages, before);

    Stream::Setup setup;
    setup.spec = m_spec;
    setup.spec.args = m_spec.argsFor(acc.configDir);
    setup.account = acc;
    setup.workingDir = request.workingDirectory;
    setup.model = request.model.startsWith(m_spec.prefix) ? request.model.mid(m_spec.prefix.size())
                                                          : request.model;
    setup.mode = request.permissionMode;
    // The thinking level this model takes: the requested one, else the nearest lower one.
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
    setup.sessionId = resume ? stored[0] : QString();
    QString prompt = QString::fromUtf8(claudecli::Provider::promptFor(request, !resume));
    // ACP has no extra instructions for every agent: they lead the message.
    QString notes = request.appendSystem;
    if (request.permissionMode == QLatin1String("plan"))
        notes.prepend(QStringLiteral(
            "Plan mode: do not change files or run commands that change anything. Read what you "
            "need, then answer with a concrete step-by-step plan for the user to approve.\n\n"));
    if (!notes.trimmed().isEmpty())
        prompt = QStringLiteral("<instructions>\n") + notes.trimmed() +
                 QStringLiteral("\n</instructions>\n\n") + prompt;
    setup.prompt = prompt;
    setup.hostTools = request.hostTools;
    setup.runHostTool = request.runHostTool;

    auto set = m_set;
    const QJsonArray messages = request.messages;
    auto onOutcome = [set, key, messages, resume](bool ok, const QString &session,
                                                  const QJsonArray &content, bool sawOutput) {
        if (!set)
            return;
        if (ok && !session.isEmpty()) {
            QJsonArray after = messages;
            after.append(QJsonObject{{"role", "assistant"}, {"content", content}});
            set(key,
                session + QLatin1Char(' ') + claudecli::Provider::historyKey(after, after.size()));
        } else if (resume && !sawOutput) {
            set(key, QString());
        }
    };
    if (m_skillsSync && !acc.executable.isEmpty())
        m_skillsSync(acc, request.workingDirectory);
    auto *s = new Stream(std::move(setup), onOutcome, parent);
    QTimer::singleShot(0, s, &Stream::start);
    return s;
}

void Provider::testConnection(std::function<void(bool, QString)> done)
{
    done(isConfigured(),
         isConfigured() ? QObject::tr("Signed in") : QObject::tr("No signed-in account"));
}

} // namespace skyrix::acp
