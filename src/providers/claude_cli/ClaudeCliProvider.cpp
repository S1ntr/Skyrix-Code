#include "providers/claude_cli/ClaudeCliProvider.h"

#include "core/EditPatch.h"
#include "core/Plugins.h"

#include "providers/claude_cli/CliInfo.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QTimer>
#include <QUuid>

namespace skyrix::claudecli {

namespace {

// How long a result held for a turn that has not begun waits for it (see holdingResult).
constexpr int kHeldResultWaitMs = 4000;

QString textOf(const QJsonValue &content)
{
    if (content.isString())
        return content.toString();
    QStringList parts;
    for (const auto &b : content.toArray()) {
        const QJsonObject o = b.toObject();
        if (o.value("type").toString() == QLatin1String("text"))
            parts << o.value("text").toString();
    }
    return parts.join(QStringLiteral("\n"));
}

QDateTime fromEpoch(const QJsonValue &v)
{
    if (v.isDouble()) {
        const double s = v.toDouble();
        return QDateTime::fromMSecsSinceEpoch(qint64(s > 1e12 ? s : s * 1000));
    }
    return QDateTime::fromString(v.toString(), Qt::ISODate);
}

// What the CLI is told when a turn it already began starts again (it may not have got to the
// request itself).
QString againNote(const QString &note, const QString &request)
{
    return (note.isEmpty()
                ? QStringLiteral("Your previous response was cut off before it was finished. "
                                 "Continue exactly where you left off and do not repeat work "
                                 "that is already done.")
                : note) +
           QStringLiteral("\n\nThe request was:\n\n") + request;
}

// Adds a message to a conversation as Skyrix's history builds it: two messages of the user in
// a row are one.
void appendMessage(QJsonArray &messages, const QJsonObject &message)
{
    if (!messages.isEmpty() && message.value("role").toString() == QLatin1String("user")) {
        QJsonObject last = messages.last().toObject();
        if (last.value("role").toString() == QLatin1String("user") &&
            last.value("content").isArray()) {
            QJsonArray content = last.value("content").toArray();
            for (const auto &b : message.value("content").toArray())
                content.append(b);
            last.insert("content", content);
            messages.replace(messages.size() - 1, last);
            return;
        }
    }
    messages.append(message);
}

} // namespace

bool LineDecoder::isUsageLimitText(const QString &text)
{
    // "You've hit your 5-hour limit · resets 11:10pm", "You've hit your limit",
    // "Claude AI usage limit reached|1796767800", "5-hour limit reached ∙ resets 3pm".
    static const QRegularExpression re(
        QStringLiteral(
            R"(hit your (?:[\w-]+ )?limit|usage limit reached|(?:5-hour|weekly|opus|session) limit reached|out of extra usage)"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(text).hasMatch();
}

// --- LineDecoder -------------------------------------------------------------------

bool LineDecoder::namesOwn(const QJsonObject &line) const
{
    if (m_own.isEmpty())
        return false;
    return line.value("user_message_uuid").toString() == m_own ||
           line.value("user_message_uuids").toArray().contains(QJsonValue(m_own));
}

QList<AgentEvent> LineDecoder::consume(const QByteArray &line)
{
    QList<AgentEvent> out;
    const QJsonObject o = QJsonDocument::fromJson(line).object();
    noteCall(o);
    if (o.isEmpty() || m_finished)
        return out;
    const QString type = o.value("type").toString();
    // A turn sent to a process that was already running: until it echoes this turn's
    // message, what it prints closes the turn before (an interrupted answer, its result);
    // only news about the background tasks counts.
    const QString echoed = type == QLatin1String("user") && o.value("isReplay").toBool()
                               ? o.value("uuid").toString()
                               : QString();
    // A line that answers this turn's message (newer CLIs say so, before the echo even).
    if (namesOwn(o)) {
        m_taken = true;
        m_begun = true;
        m_replay.clear();
        m_heldResult.clear(); // it was the stopped turn's
    }
    if (!m_replay.isEmpty()) {
        if (echoed == m_replay) {
            m_taken = true;
            m_replay.clear();
            return out;
        }
        const QString subtype = o.value("subtype").toString();
        const bool taskNews = type == QLatin1String("system") &&
                              (subtype.startsWith(QLatin1String("task_")) ||
                               subtype == QLatin1String("background_tasks_changed"));
        if (!taskNews)
            return out;
    }
    if (!echoed.isEmpty()) {
        if (echoed == m_own) // the turn's own message
            m_taken = true;
        for (qsizetype i = 0; i < m_steers.size(); ++i) {
            if (m_steers[i].first != echoed)
                continue;
            // The user wrote into the turn and the agent has read it: what it answered up to
            // here is a message of its own, what follows answers the user's.
            const QJsonArray before = assistantContent();
            if (!before.isEmpty())
                m_earlier.append(QJsonObject{{"role", "assistant"}, {"content", before}});
            m_earlier.append(QJsonObject{{"role", "user"}, {"content", m_steers[i].second}});
            m_steers.removeAt(i);
            m_blocks = {};
            m_toolBlock.clear();
            m_waiting = false;
            AgentEvent e;
            e.type = AgentEvent::Type::MessageTaken;
            e.toolId = echoed;
            e.input = QJsonObject{{"content", before}};
            out << e;
            break;
        }
        return out;
    }
    // Subagent traffic (parent_tool_use_id set) stays inside its tool call.
    const bool nested = !o.value("parent_tool_use_id").isNull() && o.contains("parent_tool_use_id");
    // Without an echo (older CLIs): an answer is one to this turn's message, unless the CLI
    // first tells the agent about tasks that were cut off.
    if (!m_notified && !nested && m_replay.isEmpty() &&
        (type == QLatin1String("assistant") || type == QLatin1String("stream_event")))
        m_taken = true;
    if (type == QLatin1String("system") && !m_taken &&
        o.value("subtype").toString() == QLatin1String("task_notification"))
        m_notified = true;
    if (type == QLatin1String("result") && !m_own.isEmpty() && !m_taken &&
        o.value("origin").toObject().value("kind").toString() == QLatin1String("task-notification"))
        return out; // the end of that news, not of this turn: its message comes next
    if (!m_begun) {
        if (type == QLatin1String("system") && !nested &&
            o.value("subtype").toString() == QLatin1String("init")) {
            m_begun = true;
            m_heldResult.clear(); // it was the stopped turn's
        } else if (type == QLatin1String("result")) {
            m_heldResult = line;
            return out;
        }
    }

    if (type == QLatin1String("system")) {
        const QString subtype = o.value("subtype").toString();
        if (subtype == QLatin1String("init")) {
            m_sessionId = o.value("session_id").toString();
            m_waiting = false; // a new model turn (after a task notification) has begun
            AgentEvent e;
            e.type = AgentEvent::Type::MessageStart;
            e.model = o.value("model").toString();
            out << e;
        } else if (!nested && subtype == QLatin1String("status") &&
                   o.value("status").toString() == QLatin1String("requesting")) {
            // (A subagent's progress belongs to its tool call, not to the turn's status.)
            AgentEvent e;
            e.type = AgentEvent::Type::Requesting;
            out << e;
        } else if (!nested && subtype == QLatin1String("thinking_tokens")) {
            // Hidden thinking (display "omitted") streams no text, only this estimate.
            AgentEvent e;
            e.type = AgentEvent::Type::ThinkingProgress;
            e.usage.outputTokens = o.value("estimated_tokens").toInteger();
            out << e;
        } else if (!nested && subtype == QLatin1String("api_retry")) {
            // The CLI retries a failed or stalled model call by itself; the turn goes on.
            AgentEvent e;
            e.type = AgentEvent::Type::Retrying;
            e.attempt = o.value("attempt").toInt();
            e.maxAttempts = o.value("max_retries").toInt();
            e.delayMs = o.value("retry_delay_ms").toInteger();
            e.waitedMs = o.value("no_response").toObject().value("waited_ms").toInteger();
            const int status = o.value("error_status").toInt();
            e.text = o.value("error").toString();
            if (status > 0)
                e.text = e.text.isEmpty() ? QString::number(status)
                                          : QStringLiteral("%1 %2").arg(status).arg(e.text);
            out << e;
        } else if (subtype == QLatin1String("background_tasks_changed")) {
            const QHash<QString, QString> before = std::exchange(m_tasks, {});
            for (const auto &v : o.value("tasks").toArray()) {
                const QJsonObject t = v.toObject();
                const QString id = t.value("task_id").toString();
                if (id.isEmpty())
                    continue;
                m_tasks.insert(id, t.value("description").toString());
                if (before.contains(id))
                    continue;
                // Work that moved to the background later (a command past its time limit)
                // is announced nowhere else.
                AgentEvent e;
                e.type = AgentEvent::Type::TaskSpawned;
                e.taskId = id;
                e.toolId = t.value("tool_use_id").toString();
                e.text = m_tasks.value(id);
                out << e;
            }
        } else if (subtype == QLatin1String("task_started") &&
                   !o.value("is_backgrounded").toBool()) {
            m_foregroundStarted = true; // the turn waits for it
        } else if (subtype == QLatin1String("task_started")) {
            m_tasks.insert(o.value("task_id").toString(), o.value("description").toString());
            AgentEvent e;
            e.type = AgentEvent::Type::TaskSpawned;
            e.taskId = o.value("task_id").toString();
            e.toolId = o.value("tool_use_id").toString();
            e.text = o.value("description").toString();
            out << e;
        } else if (subtype == QLatin1String("task_notification")) {
            const QString id = o.value("task_id").toString();
            const QString status = o.value("status").toString();
            AgentEvent e;
            e.type = AgentEvent::Type::TaskFinished;
            e.taskId = id;
            e.toolId = o.value("tool_use_id").toString();
            e.text = o.value("summary").toString();
            if (e.text.isEmpty())
                e.text = m_tasks.value(id);
            e.isError = !status.isEmpty() && status != QLatin1String("completed");
            m_tasks.remove(id);
            out << e;
        }
        return out;
    }

    if (type == QLatin1String("stream_event")) {
        if (nested)
            return out;
        const QJsonObject ev = o.value("event").toObject();
        const QString evType = ev.value("type").toString();
        if (evType == QLatin1String("message_start") || !m_call) {
            m_call = std::make_unique<anthropic::Decoder>();
            m_offset = m_maxIndex + 1;
        }
        // Each model call says at its start what it read: the meter follows the turn live,
        // and a turn that is interrupted (no `result`) still reports its context.
        if (evType == QLatin1String("message_start")) {
            const QJsonObject msg = ev.value("message").toObject();
            noteContext(msg.value("usage").toObject(), msg.value("model").toString(), out);
        }
        SseEvent sse;
        sse.event = evType;
        sse.data = QJsonDocument(ev).toJson(QJsonDocument::Compact);
        for (AgentEvent e : m_call->consume(sse)) {
            // One CLI turn is several model calls: keep only block events (indexes
            // made unique across calls) and errors; the turn ends with `result`.
            if (e.type == AgentEvent::Type::MessageStart ||
                e.type == AgentEvent::Type::MessageStop || e.type == AgentEvent::Type::UsageUpdate)
                continue;
            if (e.blockIndex >= 0) {
                e.blockIndex += m_offset;
                m_maxIndex = std::max(m_maxIndex, e.blockIndex);
            }
            out << e;
        }
        return out;
    }

    if (type == QLatin1String("assistant")) {
        if (nested)
            return out;
        // The plan's limit is used up: Claude Code answers with a message of its own
        // (model "<synthetic>", error "rate_limit"), not the model's. It is not kept as an
        // answer; the turn fails with "usage_limit".
        {
            const QJsonObject msg = o.value("message").toObject();
            const bool synthetic = msg.value("model").toString() == QLatin1String("<synthetic>");
            const QString err = o.value("error").toString();
            if (err == QLatin1String("rate_limit") ||
                (synthetic && isUsageLimitText(textOf(msg.value("content"))))) {
                m_limitHit = true;
                if (m_limitText.isEmpty())
                    m_limitText = textOf(msg.value("content")).trimmed();
                return out;
            }
        }
        // Context of this model call: what it read (input + cache). Output tokens on these
        // messages are a placeholder, and the result's totals add up every call of the turn.
        {
            const QJsonObject msg = o.value("message").toObject();
            noteContext(msg.value("usage").toObject(), msg.value("model").toString(), out);
        }
        for (const auto &v : o.value("message").toObject().value("content").toArray()) {
            QJsonObject b = v.toObject();
            const QString bt = b.value("type").toString();
            if (bt == QLatin1String("text") || bt == QLatin1String("thinking")) {
                b.remove(QStringLiteral("signature")); // bound to the CLI's conversation
                m_blocks.append(b);
            } else if (bt == QLatin1String("tool_use")) {
                m_toolBlock.insert(b.value("id").toString(), int(m_blocks.size()));
                m_blocks.append(b);
                AgentEvent e; // tool row (the partial stream may already have announced it)
                e.type = AgentEvent::Type::BlockStop;
                e.blockKind = QStringLiteral("tool_use");
                e.toolId = b.value("id").toString();
                e.toolName = b.value("name").toString();
                e.input = b.value("input").toObject();
                out << e;
            }
        }
        return out;
    }

    if (type == QLatin1String("user")) {
        if (nested)
            return out;
        for (const auto &v : o.value("message").toObject().value("content").toArray()) {
            const QJsonObject b = v.toObject();
            if (b.value("type").toString() != QLatin1String("tool_result"))
                continue;
            const QString id = b.value("tool_use_id").toString();
            const QString text = textOf(b.value("content"));
            const bool isError = b.value("is_error").toBool();
            // A file edit: what changed, with the file's line numbers.
            const QJsonObject r = o.value("tool_use_result").toObject();
            const QJsonObject reported = isError ? QJsonObject() : reportedEdit(r);
            if (m_toolBlock.contains(id)) {
                QJsonObject t = m_blocks[m_toolBlock.value(id)].toObject();
                t.insert("skyrix_result", text.left(20000));
                t.insert("skyrix_error", isError);
                if (!reported.isEmpty())
                    t.insert("skyrix_patch", cliEditPatch(t.value("name").toString(),
                                                          t.value("input").toObject(), reported));
                m_blocks[m_toolBlock.value(id)] = t;
            }
            AgentEvent e;
            e.type = AgentEvent::Type::ToolResult;
            e.toolId = id;
            e.text = text;
            e.isError = isError;
            e.input = reported;
            out << e;
            // A command left running in the background: where its output goes.
            if (const QString task = r.value("backgroundTaskId").toString(); !task.isEmpty()) {
                AgentEvent f;
                f.type = AgentEvent::Type::TaskOutputFile;
                f.taskId = task;
                f.toolId = id;
                f.path = r.value("backgroundOutputPath").toString();
                out << f;
            }
        }
        return out;
    }

    if (type.contains(QLatin1String("rate_limit"))) {
        const QJsonObject info = o.value("rate_limit_info").toObject().isEmpty()
                                     ? o
                                     : o.value("rate_limit_info").toObject();
        const QString kind =
            info.value("rateLimitType").toString(info.value("rate_limit_type").toString());
        double used = info.contains("utilization") ? info.value("utilization").toDouble(-1)
                                                   : info.value("used_percentage").toDouble(-1);
        if (used > 1.0)
            used /= 100.0;
        const QDateTime resets =
            fromEpoch(info.contains("resetsAt") ? info.value("resetsAt") : info.value("resets_at"));
        // "rejected": this window is used up (the request was refused).
        if (info.value("status").toString() == QLatin1String("rejected")) {
            m_limitHit = true;
            used = 1.0;
        }
        if (kind.startsWith(QLatin1String("five_hour"))) {
            m_limits.fiveHour = used;
            m_limits.fiveHourResets = resets;
        } else if (kind.startsWith(QLatin1String("seven_day"))) {
            m_limits.weekly = std::max(m_limits.weekly, used);
            m_limits.weeklyResets = resets;
        }
        return out;
    }

    if (type == QLatin1String("result")) {
        m_finished = true;
        const QJsonObject u = o.value("usage").toObject();
        m_usage.inputTokens = u.value("input_tokens").toInteger();
        m_usage.outputTokens = u.value("output_tokens").toInteger();
        m_usage.cacheReadTokens = u.value("cache_read_input_tokens").toInteger();
        m_usage.cacheWriteTokens = u.value("cache_creation_input_tokens").toInteger();
        if (m_sessionId.isEmpty())
            m_sessionId = o.value("session_id").toString();
        for (const auto &d : o.value("permission_denials").toArray()) {
            const QJsonObject dn = d.toObject();
            const QJsonObject in = dn.value("tool_input").toObject();
            QString what = dn.value("tool_name").toString();
            const QString target = in.value("command").toString(in.value("file_path").toString());
            if (!target.isEmpty())
                what += QStringLiteral(" (") + target.simplified().left(80) + QLatin1Char(')');
            m_denials << what;
        }
        if (!m_denials.isEmpty()) {
            AgentEvent e;
            e.type = AgentEvent::Type::PermissionRequest;
            e.text = m_denials.join(QStringLiteral(", "));
            out << e;
        }
        const QString subtype = o.value("subtype").toString();
        m_failed = o.value("is_error").toBool() ||
                   (subtype != QLatin1String("success") && !subtype.isEmpty());
        if (!m_failed && m_limitHit && !o.value("result").toString().isEmpty() &&
            isUsageLimitText(o.value("result").toString()))
            m_failed = true; // the "answer" is Claude Code's note that the limit is used up
        if (m_failed) {
            m_error = o.value("result").toString();
            if (m_limitHit || isUsageLimitText(m_error)) {
                m_limitHit = true;
                if (m_error.isEmpty())
                    m_error = m_limitText;
                // Which window ran out (unknown: the five hours, the one that does first).
                if (m_limits.fiveHour < 1.0 && m_limits.weekly < 1.0)
                    m_limits.fiveHour = 1.0;
            }
            if (m_error.isEmpty())
                m_error = subtype == QLatin1String("error_max_turns")
                              ? QObject::tr("Claude Code stopped at its turn limit.")
                              : QObject::tr("Claude Code reported an error (%1).").arg(subtype);
            AgentEvent e;
            e.type = AgentEvent::Type::Error;
            e.errorType = m_limitHit          ? QStringLiteral("usage_limit")
                          : subtype.isEmpty() ? QStringLiteral("cli_error")
                                              : subtype;
            e.text = m_error;
            out << e;
            return out;
        }
        // The model's window from the per-model usage (Agent SDK ModelUsage.contextWindow);
        // keys are model names: the one of the latest call, else the only entry.
        {
            const QJsonObject mu = o.value("modelUsage").toObject();
            qint64 window = 0;
            for (auto it = mu.begin(); it != mu.end(); ++it) {
                const QJsonObject m = it.value().toObject();
                const bool ours =
                    it.key() == m_model || m.value("canonicalModel").toString() == m_model;
                if (ours || mu.size() == 1)
                    window = m.value("contextWindow").toInteger();
                if (ours)
                    break;
            }
            if (m_lastContext > 0 || window > 0) {
                AgentEvent c;
                c.type = AgentEvent::Type::ContextUpdate;
                c.usage.inputTokens = m_lastContext;
                c.contextWindow = window;
                c.model = m_model;
                out << c;
            }
        }
        m_succeeded = true;
        m_stopReason = QStringLiteral("end_turn");
        // The turn ended just before it could read what the user wrote into it: the CLI has
        // the message and answers it next.
        if (!m_steers.isEmpty()) {
            m_finished = false;
            return out;
        }
        AgentEvent e;
        e.type = AgentEvent::Type::MessageStop;
        e.stopReason = m_stopReason;
        e.usage = m_usage;
        // Background tasks still run: the CLI waits for them and answers again.
        if (!m_tasks.isEmpty()) {
            m_finished = false;
            m_waiting = true;
            e.stopReason = QStringLiteral("background_wait");
            QStringList what = m_tasks.values();
            what.removeAll(QString());
            what.sort();
            e.text = what.join(QStringLiteral(", "));
        }
        out << e;
    }
    return out;
}

void LineDecoder::noteCall(const QJsonObject &line)
{
    const QString type = line.value("type").toString();
    const bool streamed = type == QLatin1String("stream_event");
    if (!streamed && type != QLatin1String("assistant"))
        return;
    const QString agent = line.value("parent_tool_use_id").toString();
    const QJsonObject event = line.value("event").toObject();
    const QString kind = event.value("type").toString();
    AgentEvent call;
    QJsonObject u;
    if (streamed && kind == QLatin1String("message_delta")) {
        call = m_running.value(agent);
        u = event.value("usage").toObject(); // the final figures
    } else if (!streamed || kind == QLatin1String("message_start")) {
        const QJsonObject m = (streamed ? event : line).value("message").toObject();
        call.type = AgentEvent::Type::CallUsage;
        call.messageId = m.value("id").toString();
        call.model = m.value("model").toString();
        call.conversation = line.value("session_id").toString();
        u = m.value("usage").toObject();
        if (streamed)
            m_running.insert(agent, call);
    }
    if (call.messageId.isEmpty() || u.isEmpty() || call.model == QLatin1String("<synthetic>"))
        return;
    const bool known = m_callUsage.contains(call.messageId);
    Usage &sum = m_callUsage[call.messageId];
    const Usage before = sum;
    const auto grow = [&u](qint64 &to, const char *key) {
        to = std::max(to, u.value(QLatin1String(key)).toInteger());
    };
    grow(sum.inputTokens, "input_tokens");
    grow(sum.outputTokens, "output_tokens");
    grow(sum.cacheReadTokens, "cache_read_input_tokens");
    grow(sum.cacheWriteTokens, "cache_creation_input_tokens");
    if (known && sum == before)
        return;
    call.usage = sum;
    m_calls << call;
}

void LineDecoder::noteContext(const QJsonObject &usage, const QString &model,
                              QList<AgentEvent> &out)
{
    if (!model.isEmpty())
        m_model = model;
    const qint64 ctx = usage.value("input_tokens").toInteger() +
                       usage.value("cache_read_input_tokens").toInteger() +
                       usage.value("cache_creation_input_tokens").toInteger();
    if (ctx <= 0 || ctx == m_lastContext)
        return;
    m_lastContext = ctx;
    AgentEvent c;
    c.type = AgentEvent::Type::ContextUpdate;
    c.usage.inputTokens = ctx;
    c.model = m_model;
    out << c;
}

QList<AgentEvent> LineDecoder::releaseHeldResult()
{
    const QByteArray line = std::exchange(m_heldResult, {});
    if (line.isEmpty())
        return {};
    m_begun = true;
    return consume(line);
}

QJsonArray LineDecoder::assistantContent() const
{
    QJsonArray out;
    for (const auto &v : m_blocks) {
        QJsonObject b = v.toObject();
        if (b.value("type").toString() == QLatin1String("tool_use")) {
            // Claude Code ran this tool itself: stored for display, never resent as a call.
            out.append(QJsonObject{{"type", "skyrix_tool"},
                                   {"id", b.value("id")},
                                   {"name", b.value("name")},
                                   {"input", b.value("input")},
                                   {"result", b.value("skyrix_result")},
                                   {"is_error", b.value("skyrix_error").toBool()}});
            if (b.contains("skyrix_patch")) {
                QJsonObject t = out.last().toObject();
                t.insert("patch", b.value("skyrix_patch"));
                out.replace(out.size() - 1, t);
            }
        } else {
            out.append(b);
        }
    }
    return out;
}

// --- Stream ------------------------------------------------------------------------

void CliProcess::writeLine(const QJsonObject &message)
{
    if (proc.state() == QProcess::Running)
        proc.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void CliProcess::control(const QJsonObject &request)
{
    writeLine({{"type", "control_request"},
               {"request_id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
               {"request", request}});
}

void CliProcess::release(int graceMs)
{
    setParent(nullptr);
    proc.disconnect(); // nobody reads it any more
    if (proc.state() == QProcess::NotRunning) {
        deleteLater();
        return;
    }
    connect(&proc, &QProcess::finished, this, &QObject::deleteLater);
    if (graceMs < 0) { // let it end by itself (input closed: it finishes its tasks)
        setParent(QCoreApplication::instance()); // ended with the app at the latest
        proc.closeWriteChannel();
        return;
    }
    QTimer::singleShot(graceMs, this, [this] {
        tree.kill();
        // A process that does not die still gets its object freed.
        QTimer::singleShot(5000, this, &QObject::deleteLater);
    });
}

void CliProcess::finishTasks(std::function<void(const QString &, bool, const QString &)> ended)
{
    setParent(QCoreApplication::instance()); // ended with the app at the latest
    proc.disconnect();
    if (!running() || tasks.isEmpty()) {
        release(0);
        return;
    }
    if (bridge)
        bridge->denyAll(tr("The session went on elsewhere."));
    connect(&proc, &QProcess::finished, this, &QObject::deleteLater);
    connect(&proc, &QProcess::readyReadStandardError, this,
            [this] { proc.readAllStandardError(); });
    const auto read = [this, ended = std::move(ended)] {
        while (proc.canReadLine()) {
            const QJsonObject o = QJsonDocument::fromJson(proc.readLine()).object();
            const QString subtype = o.value("subtype").toString();
            if (o.value("type").toString() != QLatin1String("system"))
                continue;
            if (subtype == QLatin1String("init")) {
                // Told about a task, the agent would go on working here, unseen, next to the
                // session's own.
                control({{"subtype", "interrupt"}});
            } else if (subtype == QLatin1String("task_notification")) {
                const QString id = o.value("task_id").toString();
                const QString what = tasks.take(id);
                const QString summary = o.value("summary").toString();
                if (ended)
                    ended(id, o.value("status").toString() != QLatin1String("completed"),
                          summary.isEmpty() ? what : summary);
            } else if (subtype == QLatin1String("background_tasks_changed")) {
                const QJsonArray left = o.value("tasks").toArray();
                if (left.isEmpty()) {
                    // The notification comes right before or after: give it a moment.
                    QTimer::singleShot(1000, this, [this] { release(0); });
                }
            }
        }
    };
    connect(&proc, &QProcess::readyReadStandardOutput, this, read);
    QTimer::singleShot(0, this, read); // what it printed while it was kept
}

Stream::Stream(const AccountRef &account, QStringList args, QByteArray prompt, QString workingDir,
               std::function<void(const LimitReport &)> limitSink,
               std::function<void(const Outcome &)> outcomeSink, QObject *parent, CliProcess *cli)
    : ProviderStream(parent), m_account(account), m_args(std::move(args)),
      m_prompt(std::move(prompt)), m_cwd(std::move(workingDir)), m_limitSink(std::move(limitSink)),
      m_outcomeSink(std::move(outcomeSink)), m_cli(cli ? cli : new CliProcess(this)),
      m_adopted(cli != nullptr)
{
    if (m_adopted) {
        QObject::disconnect(&m_cli->proc, nullptr, m_cli, nullptr); // the keeper's
        m_cli->setParent(this);
        m_decoder.setTasks(m_cli->tasks);
        m_cli->tasks.clear();
        // From the first line on, not only once the message is written: the end of a turn
        // just stopped ("send now") may arrive before start() and is not this turn's.
        m_decoder.expectReplay(m_uuid);
    } else {
        m_decoder.setOwnMessage(m_uuid);
    }
    QProcess &p = m_cli->proc;
    connect(&p, &QProcess::readyReadStandardOutput, this, &Stream::onStdout);
    connect(&p, &QProcess::readyReadStandardError, this,
            [this] { m_stderr = (m_stderr + m_cli->proc.readAllStandardError()).right(8000); });
    connect(&p, &QProcess::finished, this, [this](int code) { onFinished(code); });
    connect(&p, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            fail(QStringLiteral("cli_missing"),
                 tr("Could not start Claude Code: %1").arg(m_cli->proc.errorString()));
    });
}

Stream::~Stream()
{
    // The turn is over for Skyrix; the CLI gets a moment to save its session.
    if (m_cli)
        m_cli->release(m_done ? 3000 : 0);
}

QByteArray Stream::userLine(const QByteArray &prompt, const QString &uuid, const QString &priority)
{
    QJsonObject line{
        {"type", "user"},
        {"uuid", uuid},
        {"session_id", ""},
        {"parent_tool_use_id", QJsonValue::Null},
        {"message", QJsonObject{{"role", "user"}, {"content", QString::fromUtf8(prompt)}}}};
    if (!priority.isEmpty())
        line.insert("priority", priority);
    return QJsonDocument(line).toJson(QJsonDocument::Compact) + '\n';
}

void Stream::start()
{
    if (m_done || !m_cli)
        return; // stopped or ended before it began: the process is gone already
    if (m_adopted) {
        // The process is running: the message goes to it, its tasks run on.
        if (!m_cli->running()) {
            fail(QStringLiteral("cli_error"), tr("Claude Code exited before the turn began."));
            return;
        }
        m_cli->proc.write(userLine(m_prompt, m_uuid));
        // Lines it printed while it was kept wait in the pipe.
        if (m_cli->proc.bytesAvailable() > 0)
            QTimer::singleShot(0, this, &Stream::onStdout);
        return;
    }
    if (!m_account.signedIn || m_account.executable.isEmpty()) {
        fail(QStringLiteral("authentication_error"),
             tr("No signed-in Claude account. Add one in Settings → Subscriptions."));
        return;
    }
    QProcess &p = m_cli->proc;
    m_cli->tree.attach(p);
    p.setProcessEnvironment(m_account.env);
    p.setWorkingDirectory(m_cwd);
    runBehindApp(p);
    p.start(m_account.executable, m_args);
    // Input stays open (stream-json): the session's next turn may come to this process
    // while background tasks it started still run. It is closed when the turn ends
    // without them, and the CLI exits.
    p.write(userLine(m_prompt, m_uuid));
}

void Stream::onStdout()
{
    if (m_done || !m_cli)
        return; // a queued read after the turn ended: the output is the next turn's
    m_buffer += m_cli->proc.readAllStandardOutput();
    qsizetype nl;
    while ((nl = m_buffer.indexOf('\n')) >= 0 && !m_done) {
        const QByteArray line = m_buffer.left(nl).trimmed();
        m_buffer.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        m_sawOutput = true;
        ++m_lines;
        trace(line);
        const QList<AgentEvent> events = m_decoder.consume(line);
        for (const AgentEvent &call : m_decoder.takeCalls())
            emit event(call);
        for (const AgentEvent &e : events) {
            // With the bridge the user decided each denial; no "switch mode" hint.
            if (m_bridge && e.type == AgentEvent::Type::PermissionRequest && e.toolId.isEmpty())
                continue;
            emit event(e);
        }
        // Which conversation the turn is in, remembered as a stopped turn's from the start:
        // when Skyrix is closed or crashes meanwhile, the next message still resumes it.
        // Again when it has taken a message the user wrote into the turn.
        if (!m_done && m_outcomeSink && m_decoder.taken() &&
            m_announced != m_decoder.earlier().size()) {
            m_announced = m_decoder.earlier().size();
            m_outcomeSink(outcome(false, {}, true));
        }
        // The user's message waits for a command that has only started now: it goes on in the
        // background as well.
        if (m_decoder.takeForegroundStarted() && m_decoder.steersPending())
            m_cli->control({{"subtype", "background_tasks"}});
        if (m_decoder.finished()) {
            finishOnce(!m_decoder.failed());
            return;
        }
    }
    // A result came before this turn began: when no turn follows, it was this one's after all.
    if (m_decoder.holdingResult() && !m_done) {
        const qint64 seen = m_lines;
        QTimer::singleShot(kHeldResultWaitMs, this, [this, seen] {
            if (m_done || !m_decoder.holdingResult() || m_lines != seen)
                return;
            for (const AgentEvent &e : m_decoder.releaseHeldResult())
                emit event(e);
            if (m_decoder.finished())
                finishOnce(!m_decoder.failed());
        });
    }
}

bool Stream::keepsBackgroundWork() const
{
    return !m_done && m_cli && m_cli->running() && !m_decoder.tasks().isEmpty() && m_keep;
}

bool Stream::waitingForBackground() const { return keepsBackgroundWork() && m_decoder.waiting(); }

void Stream::yieldTurn()
{
    // What the CLI already printed decides first: the turn may have ended, or a new one
    // (after a task notification) begun, since the last read.
    if (!m_done && m_cli && m_cli->proc.bytesAvailable() > 0)
        onStdout();
    if (m_done)
        return;
    if (!keepsBackgroundWork()) {
        cancel();
        return;
    }
    const bool answered = m_decoder.waiting();
    // Still at work: the CLI stops the turn (its tasks run on); what it prints about the
    // stopped turn is skipped by the next one.
    if (!answered)
        m_cli->control({{"subtype", "interrupt"}});
    if (answered) {
        finishOnce(true); // keeps the process (finishOnce)
        return;
    }
    m_done = true;
    if (m_bridge)
        m_bridge->denyAll(tr("The user stopped the turn."));
    if (m_outcomeSink)
        m_outcomeSink(outcome(false, {}, true));
    keepProcess();
    emit finished(false, {}, {});
}

Outcome Stream::outcome(bool ok, const QJsonArray &content, bool cancelled) const
{
    Outcome o;
    o.ok = ok;
    o.sawOutput = m_sawOutput;
    o.cliSession = m_decoder.sessionId();
    o.content = content;
    o.cancelled = cancelled;
    o.taken = m_decoder.taken();
    o.earlier = m_decoder.earlier();
    return o;
}

bool Stream::steer(const QString &id, const QJsonArray &content)
{
    if (m_done || !m_cli || !m_cli->running() || content.isEmpty())
        return false;
    // The message first, then what the turn waits for moves aside (as Ctrl+B does in Claude
    // Code): the command runs on to its end and the agent reads the message right away.
    m_decoder.expectSteer(id, content);
    m_cli->proc.write(userLine(textOf(content).toUtf8(), id, QStringLiteral("next")));
    m_cli->control({{"subtype", "background_tasks"}});
    return true;
}

bool Stream::stopTask(const QString &taskId)
{
    if (!m_cli || !m_cli->running() || !m_decoder.tasks().contains(taskId))
        return false;
    m_cli->control({{"subtype", "stop_task"}, {"task_id", taskId}});
    return true;
}

void Stream::keepProcess()
{
    CliProcess *cli = std::exchange(m_cli, nullptr);
    cli->proc.disconnect(this);
    if (m_bridge)
        m_bridge->disconnect(this); // the next turn answers its prompts
    m_bridge = nullptr;
    cli->tasks = m_decoder.tasks();
    if (cli->cliSession.isEmpty() || !m_decoder.sessionId().isEmpty())
        cli->cliSession = m_decoder.sessionId();
    // Unread output (the end of a stopped turn) stays in the pipe for the next one.
    m_buffer.clear();
    m_keep(cli);
}

// Dev: SKYRIX_CLI_TRACE=<file> appends every stream-json line (conversation content,
// no credentials) to make real fixtures. Off unless set.
void Stream::trace(const QByteArray &line)
{
    static const QString path = qEnvironmentVariable("SKYRIX_CLI_TRACE");
    if (path.isEmpty())
        return;
    QFile f(path);
    if (f.open(QIODevice::Append))
        f.write(line + '\n');
}

void Stream::onFinished(int code)
{
    onStdout();
    if (m_done)
        return;
    // It ended while waiting for background tasks: the turn it answered still stands.
    if (m_decoder.waiting() && m_decoder.succeeded()) {
        finishOnce(true);
        return;
    }
    QString err = QString::fromUtf8(m_stderr).trimmed();
    if (err.isEmpty())
        err = tr("Claude Code exited (code %1) before finishing the turn.").arg(code);
    const bool auth = err.contains(QLatin1String("login"), Qt::CaseInsensitive) ||
                      err.contains(QLatin1String("auth"), Qt::CaseInsensitive);
    const bool limit = m_decoder.limitHit() || LineDecoder::isUsageLimitText(err);
    fail(limit  ? QStringLiteral("usage_limit")
         : auth ? QStringLiteral("authentication_error")
                : QStringLiteral("cli_error"),
         err.right(1500));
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
    // Background tasks still run (the agent answered, or the turn failed meanwhile): the
    // process is kept for the session's next turn. Otherwise it may exit now.
    const bool keep = m_cli && m_cli->running() && !m_decoder.tasks().isEmpty() && m_keep;
    LimitReport limits = m_decoder.limits();
    limits.accountId = m_account.id;
    if (m_limitSink && (limits.fiveHour >= 0 || limits.weekly >= 0))
        m_limitSink(limits);
    if (m_bridge)
        m_bridge->denyAll(tr("The turn ended."));
    const QJsonArray content = ok ? m_decoder.assistantContent() : QJsonArray();
    if (m_outcomeSink)
        m_outcomeSink(outcome(ok, content, false));
    if (keep)
        keepProcess();
    else if (m_cli)
        m_cli->proc.closeWriteChannel();
    emit finished(ok, content, m_decoder.stopReason());
}

void Stream::setBridge(PermissionBridge *bridge, HostToolRunner runHostTool)
{
    m_bridge = bridge;
    // It lives with the process: the CLI was started with its address.
    bridge->setParent(m_cli);
    m_cli->bridge = bridge;
    // A Skyrix tool Claude Code called: run it in Skyrix, answer the call.
    connect(bridge, &PermissionBridge::toolCalled, this,
            [this, runHostTool](const QString &id, const QString &name, const QJsonObject &input,
                                const QString &callId) {
                QPointer<PermissionBridge> b = m_bridge;
                if (!b)
                    return;
                if (m_done || !runHostTool) {
                    b->answerTool(id, tr("Not available now."), true);
                    return;
                }
                runHostTool(name, input, callId,
                            [b, id](const QString &text, bool isError, const QJsonArray &images) {
                                if (b)
                                    b->answerTool(id, text, isError, images);
                            });
            });
    connect(
        bridge, &PermissionBridge::requested, this,
        [this](const QString &id, const QString &tool, const QJsonObject &input, const QString &) {
            if (!m_bridge)
                return;
            if (m_done) {
                m_bridge->respond(id, false, tr("The turn ended."));
                return;
            }
            AgentEvent e;
            e.type = AgentEvent::Type::PermissionRequest;
            e.toolId = id;
            e.toolName = tool;
            e.input = input;
            emit event(e);
        });
}

void Stream::answerPermission(const QString &requestId, bool allow, const QString &message)
{
    if (m_bridge)
        m_bridge->respond(requestId, allow, message);
}

void Stream::cancel()
{
    if (m_done)
        return;
    m_done = true;
    if (m_bridge)
        m_bridge->denyAll(tr("The user stopped the turn."));
    if (m_outcomeSink)
        m_outcomeSink(outcome(false, {}, true));
    if (CliProcess *cli = std::exchange(m_cli, nullptr))
        cli->release(0);
    emit finished(false, {}, {});
}

// --- Provider ----------------------------------------------------------------------

QList<ModelInfo> Provider::models() const
{
    // As the CLI reported them for the account (asked in the background, never here:
    // this runs on the UI thread). Empty until the first answer.
    QList<ModelInfo> out;
    if (!isConfigured())
        return out;
    const AccountRef acc = m_account();
    if (!acc.models.isEmpty()) {
        const QList<ReleasedModel> released = m_releases ? m_releases() : QList<ReleasedModel>();
        QString key = acc.plan + acc.models;
        for (const ReleasedModel &r : released)
            key += QLatin1Char('|') + r.id;
        if (key != m_modelsKey) {
            m_modelsKey = key;
            QJsonArray reported = QJsonDocument::fromJson(acc.models.toUtf8()).array();
            for (const auto &v : modelreleases::newerThanCli(reported, released))
                reported.append(v);
            m_models = InfoRequest::modelsFrom(reported, acc.plan);
            for (ModelInfo &m : m_models)
                m.provider = id();
        }
        out = m_models;
    }
    return out;
}

bool Provider::isConfigured() const
{
    const AccountRef acc = m_account ? m_account() : AccountRef();
    // Claude Code needs a paid plan: a Free account cannot run it.
    return acc.signedIn && !acc.executable.isEmpty() && acc.plan != QLatin1String("free");
}

bool Provider::usesBridge(const QString &mode)
{
    // Like the native agent: Ask asks for edits and commands, Auto-edit for commands; in
    // Plan mode the plan (ExitPlanMode) comes to the user for approval.
    return mode == QLatin1String("ask") || mode == QLatin1String("auto") ||
           mode == QLatin1String("plan");
}

QString Provider::permissionModeFor(const QString &mode)
{
    if (mode == QLatin1String("plan"))
        return QStringLiteral("plan");
    if (mode == QLatin1String("auto"))
        return QStringLiteral("acceptEdits");
    if (mode == QLatin1String("full"))
        return QStringLiteral("bypassPermissions");
    // ask: `-p` cannot prompt, so anything needing approval is refused and reported.
    return QStringLiteral("dontAsk");
}

QString Provider::cliModel(const QString &modelId)
{
    return modelId.startsWith(QLatin1String("sub:claude:")) ? modelId.mid(11) : modelId;
}

QStringList Provider::arguments(const ChatRequest &request, const QString &cliSessionId,
                                bool resume, const QString &bridgeConfig)
{
    const bool bridged = !bridgeConfig.isEmpty() && usesBridge(request.permissionMode);
    // Messages come as stream-json lines on an input kept open (see CliProcess), each echoed
    // back so a turn knows where its own output starts.
    QStringList args{QStringLiteral("-p"),
                     QStringLiteral("--input-format"),
                     QStringLiteral("stream-json"),
                     QStringLiteral("--replay-user-messages"),
                     QStringLiteral("--output-format"),
                     QStringLiteral("stream-json"),
                     QStringLiteral("--verbose"),
                     QStringLiteral("--include-partial-messages"),
                     QStringLiteral("--model"),
                     cliModel(request.model),
                     QStringLiteral("--permission-mode"),
                     bridged && request.permissionMode == QLatin1String("ask")
                         ? QStringLiteral("manual")
                         : permissionModeFor(request.permissionMode)};
    if (bridged)
        args << QStringLiteral("--mcp-config") << bridgeConfig
             << QStringLiteral("--permission-prompt-tool") << PermissionBridge::toolName();
    if (request.permissionMode == QLatin1String("full"))
        args << QStringLiteral("--allow-dangerously-skip-permissions");
    if (!request.effort.isEmpty())
        args << QStringLiteral("--effort") << request.effort;
    args << (resume ? QStringLiteral("--resume") : QStringLiteral("--session-id")) << cliSessionId;
    return args;
}

QByteArray Provider::promptFor(const ChatRequest &request, bool freshSession)
{
    if (request.messages.isEmpty())
        return {};
    QString last = textOf(request.messages.last().toObject().value("content"));
    qsizetype count = request.messages.size() - 1; // what came before the new message
    if (request.messages.last().toObject().value("role").toString() == QLatin1String("assistant")) {
        last = request.note; // it only goes on from its own unfinished answer
        ++count;
    } else if (!request.note.isEmpty()) {
        last += QStringLiteral("\n\n") + request.note;
    }
    if (!freshSession || count < 1)
        return last.toUtf8();
    QString earlier;
    for (qsizetype i = 0; i < count; ++i) {
        const QJsonObject m = request.messages[i].toObject();
        const QString t = textOf(m.value("content")).trimmed();
        if (t.isEmpty())
            continue;
        earlier +=
            (m.value("role").toString() == QLatin1String("user") ? QStringLiteral("User: ")
                                                                 : QStringLiteral("Assistant: ")) +
            t + QStringLiteral("\n\n");
    }
    return (QStringLiteral("Earlier in this conversation (continue from it):\n\n") +
            earlier.right(60000) + QStringLiteral("---\n\n") + last)
        .toUtf8();
}

QString Provider::historyKey(const QJsonArray &messages, qsizetype count)
{
    QJsonArray prefix;
    for (qsizetype i = 0; i < count && i < messages.size(); ++i)
        prefix.append(messages[i]);
    return QString::fromLatin1(
        QCryptographicHash::hash(QJsonDocument(prefix).toJson(QJsonDocument::Compact),
                                 QCryptographicHash::Sha256)
            .toHex());
}

std::optional<QByteArray> Provider::continuation(const QJsonArray &messages, const QString &history,
                                                 bool partial, const QString &note)
{
    if (messages.isEmpty() || history.isEmpty())
        return std::nullopt;
    const qsizetype before = messages.size() - 1; // everything but the new message
    const QJsonObject last = messages.last().toObject();
    const QString asked = textOf(last.value("content"));
    if (last.value("role").toString() == QLatin1String("assistant")) {
        // What Skyrix kept of the turn that was cut off comes last: it only goes on.
        if (partial && !note.isEmpty() && history == historyKey(messages, before))
            return note.toUtf8();
        return std::nullopt;
    }
    const QByteArray text =
        (note.isEmpty() ? asked : asked + QStringLiteral("\n\n") + note).toUtf8();
    if (!partial)
        return before > 0 && history == historyKey(messages, before)
                   ? std::optional<QByteArray>(text)
                   : std::nullopt;
    // What Skyrix kept of the turn that was cut off, then the new message.
    if (before >= 2 &&
        messages[before - 1].toObject().value("role").toString() == QLatin1String("assistant") &&
        history == historyKey(messages, before - 1))
        return text;
    // The same without anything kept of it.
    if (before > 0 && history == historyKey(messages, before))
        return text;
    // It was cut off before it showed anything: the new message follows the turn's own one
    // directly, and Skyrix's history has both as one.
    const QJsonArray blocks = last.value("content").toArray();
    for (qsizetype k = blocks.size() - 1; k > 0; --k) {
        QJsonArray head, rest;
        for (qsizetype i = 0; i < blocks.size(); ++i)
            (i < k ? head : rest).append(blocks[i]);
        QJsonObject cut = last;
        cut.insert("content", head);
        QJsonArray seen = messages;
        seen.replace(before, cut);
        if (history == historyKey(seen, seen.size()))
            return textOf(rest).toUtf8();
    }
    // The same request again (Retry): the agent goes on from what it did.
    if (history == historyKey(messages, messages.size()))
        return againNote(note, asked).toUtf8();
    return std::nullopt;
}

bool Provider::carrySession(const QString &fromConfigDir, const QString &toConfigDir,
                            const QString &cliSession)
{
    if (fromConfigDir.isEmpty() || toConfigDir.isEmpty() || cliSession.isEmpty() ||
        QDir::cleanPath(fromConfigDir) == QDir::cleanPath(toConfigDir))
        return false;
    // <config>/projects/<the project folder, as Claude Code names it>/<session>.jsonl, and
    // beside it a folder of the same name (subagents, large tool results). Found by the
    // session id, so the folder name never has to be worked out.
    const QString file = cliSession + QStringLiteral(".jsonl");
    const QDir from(fromConfigDir + QStringLiteral("/projects"));
    for (const QString &project : from.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString source = from.filePath(project + QLatin1Char('/') + file);
        if (!QFile::exists(source))
            continue;
        const QString dir = toConfigDir + QStringLiteral("/projects/") + project;
        if (!QDir().mkpath(dir))
            return false;
        const QString target = dir + QLatin1Char('/') + file;
        // The newer copy wins: the other account may have gone on with it since.
        QFile::remove(target);
        if (!QFile::copy(source, target))
            return false;
        const std::function<void(const QString &, const QString &)> copyTree =
            [&copyTree](const QString &src, const QString &dst) {
                QDir().mkpath(dst);
                const QDir d(src);
                for (const QFileInfo &f :
                     d.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
                    const QString to = dst + QLatin1Char('/') + f.fileName();
                    if (f.isDir()) {
                        copyTree(f.filePath(), to);
                    } else {
                        QFile::remove(to);
                        QFile::copy(f.filePath(), to);
                    }
                }
            };
        const QString side = from.filePath(project + QLatin1Char('/') + cliSession);
        if (QFileInfo(side).isDir())
            copyTree(side, dir + QLatin1Char('/') + cliSession);
        return true;
    }
    return false;
}

ProviderStream *Provider::stream(const ChatRequest &request, QObject *parent)
{
    AccountRef acc = m_account ? m_account() : AccountRef();
    if (m_turnsDisabled)
        acc.executable.clear(); // demo data: never spend a real plan's quota
    // A CLI conversation belongs to one account (its config folder holds the session).
    // Stored as "<cli session id> <history key>".
    const QString key = QStringLiteral("claude:%1:%2").arg(acc.id, request.sessionKey);
    // The session's latest CLI conversation whichever account had it: after switching
    // accounts it is carried over instead of starting again from a plain-text summary.
    const QString lastKey = QStringLiteral("claude:last:%1").arg(request.sessionKey);
    const QString configDir = acc.env.value(QStringLiteral("CLAUDE_CONFIG_DIR"));
    const QStringList stored =
        (m_getSession ? m_getSession(key) : QString()).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    // What the CLI conversation still has to be told, when it is where Skyrix's history
    // stands (whole, or up to a turn that was cut off).
    std::optional<QByteArray> next;
    if (stored.size() == 2 || (stored.size() == 3 && stored[2] == QLatin1String("partial")))
        next = continuation(request.messages, stored[1], stored.size() == 3, request.note);
    bool resume = next.has_value();
    QString cliSession = resume ? stored[0] : QString();
    if (!resume && m_getSession) {
        const QJsonObject last = QJsonDocument::fromJson(m_getSession(lastKey).toUtf8()).object();
        const QString id = last.value("session").toString();
        if (last.value("account").toString() != acc.id && !id.isEmpty()) {
            next = continuation(request.messages, last.value("history").toString(),
                                last.value("partial").toBool(), request.note);
            if (next && carrySession(last.value("dir").toString(), configDir, id)) {
                resume = true;
                cliSession = id;
            }
        }
    }
    const QByteArray prompt = resume ? *next : promptFor(request, true);
    if (!resume)
        cliSession = QUuid::createUuid().toString(QUuid::WithoutBraces);
    // The session's process from the turn before still runs background tasks it started:
    // this turn goes to it, so they run on. Only when it continues that conversation
    // (the user went back or another model answered meanwhile: it is ended).
    CliProcess *kept = takeKept(key);
    if (kept && !(resume && kept->cliSession == cliSession)) {
        kept->release(0);
        kept = nullptr;
    }
    // The session went on with another account: what the agent left running there runs to its
    // end, without the agent.
    const QString ofSession = QLatin1Char(':') + request.sessionKey;
    for (const QString &other : m_kept.keys())
        if (other != key && other.endsWith(ofSession))
            if (CliProcess *cli = takeKept(other))
                finishAlone(request.sessionKey, cli);

    auto setSession = m_setSession;
    const QJsonArray messages = request.messages;
    const QString accountId = acc.id;
    auto onOutcome = [setSession, key, lastKey, accountId, configDir, messages, cliSession,
                      resume](const Outcome &o) {
        if (!setSession)
            return;
        auto remember = [&](const QString &id, const QString &history, bool partial) {
            setSession(key, id + QLatin1Char(' ') + history +
                                (partial ? QStringLiteral(" partial") : QString()));
            setSession(lastKey, QString::fromUtf8(QJsonDocument(QJsonObject{{"account", accountId},
                                                                            {"dir", configDir},
                                                                            {"session", id},
                                                                            {"history", history},
                                                                            {"partial", partial}})
                                                      .toJson(QJsonDocument::Compact)));
        };
        const QString id = o.cliSession.isEmpty() ? cliSession : o.cliSession;
        QJsonArray after = messages;
        for (const auto &m : o.earlier) // the user wrote into the turn
            appendMessage(after, m.toObject());
        if (o.ok) {
            after.append(QJsonObject{{"role", "assistant"}, {"content", o.content}});
            remember(id, historyKey(after, after.size()), false);
        } else if (o.taken) {
            // Stopped or failed midway: the CLI saved what it got to.
            remember(id, historyKey(after, after.size()), true);
        } else if (o.sawOutput) {
            // It never got to this turn's message: its conversation stands where it stood.
        } else if (resume && !o.cancelled) {
            // The CLI could not resume it: start over next time.
            setSession(key, QString());
            setSession(lastKey, QString());
        }
    };
    const auto keeper = [this, key](CliProcess *cli) { keep(key, cli); };
    if (kept) {
        // Started with another model or mode: switched the way the CLI allows mid-session
        // (the effort it keeps).
        const bool bridged = kept->bridge && usesBridge(request.permissionMode);
        const QString mode = bridged && request.permissionMode == QLatin1String("ask")
                                 ? QStringLiteral("manual")
                                 : permissionModeFor(request.permissionMode);
        if (kept->permissionMode != mode) {
            kept->control({{"subtype", "set_permission_mode"}, {"mode", mode}});
            kept->permissionMode = mode;
        }
        if (const QString model = cliModel(request.model); kept->model != model) {
            kept->control({{"subtype", "set_model"}, {"model", model}});
            kept->model = model;
        }
        auto *s = new Stream(acc, {}, prompt, request.workingDirectory, m_limitSink, onOutcome,
                             parent, kept);
        s->setKeeper(keeper);
        if (kept->bridge) {
            kept->bridge->setHostTools(request.hostTools);
            s->setBridge(kept->bridge, request.runHostTool);
        }
        QTimer::singleShot(0, s, &Stream::start);
        return s;
    }
    // Ask and Auto-edit: what Claude Code would prompt for comes to the user (falls back
    // to refusing it).
    // Also when Skyrix tools are offered (side chat messages), in every mode.
    PermissionBridge *bridge = nullptr;
    const bool prompts = m_bridgeEnabled && usesBridge(request.permissionMode);
    if ((prompts || !request.hostTools.isEmpty()) && !acc.executable.isEmpty()) {
        bridge = new PermissionBridge;
        bridge->setHostTools(request.hostTools);
        if (bridge->listen() && !bridge->writeConfigFile().isEmpty()) {
            acc.env.insert(QStringLiteral("MCP_TOOL_TIMEOUT"), QStringLiteral("86400000"));
        } else {
            delete bridge;
            bridge = nullptr;
        }
    }
    // The effort this model takes: the nearest lower level, none when it has no setting.
    ChatRequest run = request;
    for (const ModelInfo &m : acc.models.isEmpty() ? QList<ModelInfo>() : models()) {
        if (m.id != request.model)
            continue;
        static const QStringList order{QStringLiteral("low"), QStringLiteral("medium"),
                                       QStringLiteral("high"), QStringLiteral("xhigh"),
                                       QStringLiteral("max")};
        qsizetype i = m.supportsEffort ? order.indexOf(run.effort) : -1;
        while (i >= 0 && !m.effortLevels.contains(order[i]))
            --i;
        run.effort = i >= 0 ? order[i] : QString();
    }
    QStringList args =
        arguments(run, cliSession, resume, bridge && prompts ? bridge->configFile() : QString());
    if (bridge && !prompts) // only the Skyrix tools: the server, no permission prompts
        args << QStringLiteral("--mcp-config") << bridge->configFile();
    // The user's rules, and the Skyrix tools without a prompt.
    QStringList allowed = request.allowedTools;
    if (bridge)
        for (const ToolSpec &t : request.hostTools)
            allowed << PermissionBridge::hostToolName(t.name);
    if (!allowed.isEmpty())
        args << QStringLiteral("--allowedTools") << allowed.join(QLatin1Char(','));
    QStringList disallowed = request.disallowedTools;
    if (m_foreignSkills)
        for (const QString &name : m_foreignSkills(
                 request.workingDirectory, acc.env.value(QStringLiteral("CLAUDE_CONFIG_DIR"))))
            disallowed << QStringLiteral("Skill(%1)").arg(name);
    if (!disallowed.isEmpty())
        args << QStringLiteral("--disallowedTools") << disallowed.join(QLatin1Char(','));
    // Skyrix's skills as a plugin (official --plugin-dir; Claude Code reads the
    // project's own .claude/skills itself).
    if (m_pluginDir)
        if (const QString dir = m_pluginDir(request.workingDirectory); !dir.isEmpty())
            args << QStringLiteral("--plugin-dir") << dir;
    // The user's enabled plugins, as they are (Claude Code reads the same format).
    for (const Plugin &p : enabledPlugins())
        args << QStringLiteral("--plugin-dir") << QDir::toNativeSeparators(p.dir);
    // Extra instructions (a side chat's main conversation): from a file, the command line
    // has a length limit.
    QTemporaryFile *appendFile = nullptr;
    if (!request.appendSystem.isEmpty()) {
        appendFile =
            new QTemporaryFile(QDir::tempPath() + QStringLiteral("/skyrix-system-XXXXXX.md"));
        if (appendFile->open()) {
            appendFile->write(request.appendSystem.toUtf8());
            appendFile->flush();
            args << QStringLiteral("--append-system-prompt-file") << appendFile->fileName();
        }
    }
    // Skyrix's own hooks (.skyrix/settings.json once approved, the user's): official --settings.
    QTemporaryFile *settingsFile = nullptr;
    if (!request.settingsJson.isEmpty()) {
        settingsFile =
            new QTemporaryFile(QDir::tempPath() + QStringLiteral("/skyrix-settings-XXXXXX.json"));
        if (settingsFile->open()) {
            settingsFile->write(request.settingsJson);
            settingsFile->flush();
            args << QStringLiteral("--settings") << settingsFile->fileName();
            // The variable Skyrix's hooks know the project folder by (Claude Code sets its own).
            acc.env.insert(QStringLiteral("SKYRIX_PROJECT_DIR"),
                           QDir::toNativeSeparators(request.workingDirectory));
        }
    }
    // The user's MCP servers from Skyrix's settings (it reads the project's .mcp.json itself).
    // Variables are expanded in it: a file only its owner can read (QTemporaryFile).
    QTemporaryFile *mcpFile = nullptr;
    if (!request.mcpConfigJson.isEmpty()) {
        mcpFile =
            new QTemporaryFile(QDir::tempPath() + QStringLiteral("/skyrix-servers-XXXXXX.json"));
        if (mcpFile->open()) {
            mcpFile->write(request.mcpConfigJson);
            mcpFile->flush();
            args << QStringLiteral("--mcp-config") << mcpFile->fileName();
        }
    }
    // Background commands may run as long as they need (by default the CLI ends them a while
    // after its input closes).
    acc.env.insert(QStringLiteral("CLAUDE_CODE_PRINT_BG_WAIT_CEILING_MS"), QStringLiteral("0"));
    auto *s =
        new Stream(acc, args, prompt, request.workingDirectory, m_limitSink, onOutcome, parent);
    s->setKeeper(keeper);
    // Removed with the process (a kept one still reads them).
    CliProcess *cli = s->process();
    cli->model = args.value(args.indexOf(QStringLiteral("--model")) + 1);
    cli->permissionMode = args.value(args.indexOf(QStringLiteral("--permission-mode")) + 1);
    cli->cliSession = std::move(cliSession);
    watchProcess(request.sessionKey, cli);
    if (mcpFile)
        mcpFile->setParent(cli);
    if (appendFile)
        appendFile->setParent(cli);
    if (settingsFile)
        settingsFile->setParent(cli);
    if (bridge)
        s->setBridge(bridge, request.runHostTool);
    QTimer::singleShot(0, s, &Stream::start);
    return s;
}

void Provider::watchProcess(const QString &sessionKey, CliProcess *cli)
{
    m_processes->latest.insert(sessionKey, cli);
    std::weak_ptr<Processes> weak = m_processes; // it may outlive the provider
    QObject::connect(cli, &QObject::destroyed, QCoreApplication::instance(), [weak, sessionKey] {
        const auto all = weak.lock();
        if (!all || all->latest.value(sessionKey))
            return;
        all->latest.remove(sessionKey);
        if (all->ended)
            all->ended(sessionKey);
    });
}

void Provider::finishAlone(const QString &sessionKey, CliProcess *cli)
{
    std::weak_ptr<Processes> weak = m_processes; // it may outlive the provider
    cli->finishTasks([weak, sessionKey](const QString &task, bool failed, const QString &summary) {
        if (const auto all = weak.lock(); all && all->taskEnded)
            all->taskEnded(sessionKey, task, failed, summary);
    });
}

void Provider::keep(const QString &key, CliProcess *cli)
{
    if (QPointer<CliProcess> old = m_kept.take(key); old && old != cli)
        old->release(0);
    cli->setParent(QCoreApplication::instance());
    m_kept.insert(key, cli);
    QObject::connect(&cli->proc, &QProcess::finished, cli, &QObject::deleteLater);
    // Not taken: its tasks run to their end, then it is ended.
    static constexpr int kKeptMs = 10 * 60 * 1000;
    QPointer<CliProcess> guard = cli;
    QTimer::singleShot(kKeptMs, cli, [this, key, guard] {
        if (!guard || m_kept.value(key) != guard)
            return;
        m_kept.remove(key);
        finishAlone(key.section(QLatin1Char(':'), 2), guard);
    });
    if (!cli->running())
        cli->release(0);
}

CliProcess *Provider::takeKept(const QString &key)
{
    QPointer<CliProcess> cli = m_kept.take(key);
    if (cli && !cli->running()) {
        cli->release(0);
        return nullptr;
    }
    return cli.data();
}

bool Provider::probeContext(const QString &sessionKey, const QString &model,
                            const QString &workingDir, QObject *context,
                            std::function<void(const QVariantMap &)> done)
{
    const AccountRef acc = m_account ? m_account() : AccountRef();
    if (m_turnsDisabled || !acc.signedIn || acc.executable.isEmpty())
        return false;
    // The CLI conversation of this session (see stream()); none yet = nothing to count.
    const QString key = QStringLiteral("claude:%1:%2").arg(acc.id, sessionKey);
    QStringList stored =
        (m_getSession ? m_getSession(key) : QString()).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (stored.isEmpty() && m_getSession) {
        // Just switched accounts: the conversation the next turn carries over.
        const QJsonObject last =
            QJsonDocument::fromJson(
                m_getSession(QStringLiteral("claude:last:%1").arg(sessionKey)).toUtf8())
                .object();
        const QString id = last.value("session").toString();
        if (last.value("account").toString() != acc.id &&
            carrySession(last.value("dir").toString(),
                         acc.env.value(QStringLiteral("CLAUDE_CONFIG_DIR")), id))
            stored = QStringList{id};
    }
    if (stored.isEmpty())
        return false;
    // As a turn sees it (model, plugins, the user's MCP servers, the folder's memory
    // files), without the permission bridge, which only lives during a turn.
    QStringList args{QStringLiteral("-p"),
                     QStringLiteral("--input-format"),
                     QStringLiteral("stream-json"),
                     QStringLiteral("--output-format"),
                     QStringLiteral("stream-json"),
                     QStringLiteral("--verbose"),
                     QStringLiteral("--model"),
                     cliModel(model),
                     QStringLiteral("--resume"),
                     stored[0],
                     QStringLiteral("--no-session-persistence")};
    if (m_pluginDir)
        if (const QString dir = m_pluginDir(workingDir); !dir.isEmpty())
            args << QStringLiteral("--plugin-dir") << dir;
    // The user's enabled plugins, as they are (Claude Code reads the same format).
    for (const Plugin &p : enabledPlugins())
        args << QStringLiteral("--plugin-dir") << QDir::toNativeSeparators(p.dir);
    auto *probe = new ContextProbe(acc, workingDir, args);
    QObject::connect(probe, &ContextProbe::finished, context,
                     [probe, done = std::move(done)](const QVariantMap &detail) {
                         probe->deleteLater();
                         done(detail);
                     });
    // The caller may go first: the probe still ends and frees itself.
    QObject::connect(probe, &ContextProbe::finished, probe, &QObject::deleteLater);
    probe->start();
    return true;
}

void Provider::testConnection(std::function<void(bool, QString)> done)
{
    done(isConfigured(),
         isConfigured() ? QObject::tr("Signed in") : QObject::tr("No signed-in account"));
}

} // namespace skyrix::claudecli
