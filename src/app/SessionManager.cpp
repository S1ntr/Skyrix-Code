#include "app/SessionManager.h"

#include "lsp/LspHost.h"
#include "tools/LspTool.h"

#include "core/AgentDefs.h"
#include "core/CallProgress.h"
#include "core/EditPatch.h"
#include "core/ToolLabels.h"
#include "tools/GitTools.h"

#include "core/Attachments.h"
#include "core/FuzzyMatcher.h"
#include "core/Mentions.h"
#include "core/ProjectMemory.h"
#include "core/Skills.h"
#include "core/SlashCommands.h"
#include "mcp/McpConfig.h"
#include "mcp/McpHost.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLinearGradient>
#include <QLocale>
#include <QTimer>

#include <QPainter>
#include <QRegularExpression>
#include <QUrl>
#include <QUuid>
#include <algorithm>

#include "app/StatsController.h"
#include "core/TextDiff.h"
#include "providers/IProvider.h"
#include "providers/ProviderRegistry.h"
#include "providers/claude_cli/CliInfo.h"
#include "tools/AskUserTool.h"
#include "tools/ShellTool.h"

#include <QProcess>
#include <QStandardPaths>
#include <QSysInfo>

namespace skyrix {

namespace {

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

// "850", "1.2k", "34k": a token count in the status line.
QString compactCount(qint64 n)
{
    if (n < 1000)
        return QString::number(n);
    if (n < 10000)
        return QLocale().toString(static_cast<double>(n) / 1000.0, 'f', 1) + QLatin1Char('k');
    return QString::number(n / 1000) + QLatin1Char('k');
}

// "45 s", "5:30": how long something took, for the status line.
QString minutesSeconds(qint64 ms)
{
    const qint64 s = ms / 1000;
    if (s < 60)
        return QObject::tr("%1 s").arg(s);
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

// One line for a notice or the status: a background task's text is often the whole
// (multi-line) command when it has no description.
QString oneLine(const QString &text)
{
    constexpr qsizetype maxLength = 160;
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QString line;
    for (const QString &l : lines)
        if (line = l.simplified(); !line.isEmpty())
            break;
    const bool more = lines.size() > 1 || line.size() > maxLength;
    line.truncate(maxLength);
    return more ? line + QStringLiteral("…") : line;
}

QJsonArray textContent(const QString &text)
{
    return QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}};
}

// "path<TAB>lines<TAB>kind<TAB>note": what the transcript shows for an attached mention.
QString mentionChip(const MentionAttachment &a)
{
    const QString lines = a.from > 0 ? QStringLiteral("%1-%2").arg(a.from).arg(a.to) : QString();
    return a.path + QLatin1Char('\t') + lines + QLatin1Char('\t') +
           (a.dir ? QStringLiteral("dir") : QStringLiteral("file")) + QLatin1Char('\t') + a.note;
}

QString mentionChips(const QJsonArray &content)
{
    QStringList out;
    for (const auto &b : content) {
        const QString chip = b.toObject().value("skyrix_mention").toString();
        if (!chip.isEmpty())
            out << chip;
    }
    return out.join(QLatin1Char('\n'));
}

QString friendlyTitle(const QString &type)
{
    if (type == QLatin1String("authentication_error") || type == QLatin1String("permission_error"))
        return QObject::tr("API key rejected");
    if (type == QLatin1String("overloaded_error"))
        return QObject::tr("Provider overloaded");
    if (type == QLatin1String("rate_limit_error"))
        return QObject::tr("Rate limited");
    if (type == QLatin1String("usage_limit"))
        return QObject::tr("Usage limit reached");
    if (type == QLatin1String("connection") || type == QLatin1String("timeout"))
        return QObject::tr("Connection problem");
    return QObject::tr("Request failed");
}

QString friendlyError(const QString &type, const QString &message)
{
    if (type == QLatin1String("authentication_error"))
        return QObject::tr("The provider rejected the API key. Check it in Settings → Models.");
    if (type == QLatin1String("overloaded_error"))
        return QObject::tr("The provider is overloaded right now. Try again in a moment.");
    if (type == QLatin1String("rate_limit_error"))
        return QObject::tr("Rate limit reached. Wait a moment, then retry.");
    if (type == QLatin1String("usage_limit"))
        return (message.isEmpty() ? QObject::tr("This account's plan limit is used up.")
                                  : message) +
               QStringLiteral("\n\n") +
               QObject::tr("To go on with another signed-in account by itself, turn on Settings → "
                           "Advanced → Switch accounts by usage.");
    return message.isEmpty() ? QObject::tr("The request failed.") : message;
}

} // namespace

SessionManager::SessionManager(QString dbConnection, ProviderRegistry *registry,
                               StatsController *stats, QObject *parent)
    : QObject(parent), m_store(dbConnection), m_registry(registry), m_stats(stats),
      m_checkpoints(dbConnection)
{
    m_model = m_store.setting(QStringLiteral("run.model"));
    m_effort = m_store.setting(QStringLiteral("run.effort"), m_effort);
    m_fullAutoAllowed =
        m_store.setting(QStringLiteral("security.allowFullAuto")) == QLatin1String("1");
    m_permission = effectiveMode(m_store.setting(QStringLiteral("run.permission"), m_permission));
    m_sandbox = m_store.setting(QStringLiteral("run.sandbox")) == QLatin1String("1");
    const QList<ProjectRecord> projects = m_store.projects();
    const QString last = m_store.setting(QStringLiteral("ui.project"));
    for (const ProjectRecord &p : projects)
        if (p.id == last)
            m_currentProject = p.id;
    if (m_currentProject.isEmpty() && !projects.isEmpty())
        m_currentProject = projects.first().id;
    // Messages queued before a restart wait until sent.
    const QJsonObject queues =
        QJsonDocument::fromJson(m_store.setting(QStringLiteral("queues")).toUtf8()).object();
    for (auto it = queues.constBegin(); it != queues.constEnd(); ++it)
        if (m_store.session(it.key()))
            for (const QJsonValue &t : it.value().toArray()) {
                // A text, or {text, attachments} when pictures or files came with it.
                const QJsonObject o = t.toObject();
                const QString text = t.isString() ? t.toString() : o.value("text").toString();
                const QVariantList files = o.value("attachments").toArray().toVariantList();
                if (!text.isEmpty() || !files.isEmpty())
                    m_queues[it.key()].append({newId(), text, files});
            }
    rebuildProjects();

    // Relative times in the sidebar ("5m", "2h") stay current.
    m_clock.setInterval(60 * 1000);
    connect(&m_clock, &QTimer::timeout, this, &SessionManager::rebuildProjects);
    m_waitingCheck.setInterval(300);
    connect(&m_waitingCheck, &QTimer::timeout, this, [this] {
        if (m_runs.isEmpty())
            m_waitingCheck.stop();
        if (waitingSessions() != m_waiting)
            rebuildProjects(); // reads m_runs again
    });
    connect(this, &SessionManager::currentChanged, this, &SessionManager::queueChanged);
    connect(this, &SessionManager::currentChanged, this, &SessionManager::sideChanged);
    connect(this, &SessionManager::currentChanged, this, &SessionManager::planChanged);
    connect(this, &SessionManager::currentChanged, this, &SessionManager::backgroundChanged);
    connect(&m_background, &BackgroundProcesses::changed, this, &SessionManager::backgroundChanged);
    // A command that went on in the background by itself: the agent hears how it ended.
    connect(&m_background, &BackgroundProcesses::movedEnded, this,
            [this](const QString &id, const QString &sessionId) {
                if (!m_store.session(sessionId))
                    return;
                QString command;
                for (const auto &i : m_background.list(sessionId))
                    if (i.id == id)
                        command = i.command;
                m_agentReports[sessionId].append(
                    {id, QStringLiteral("The background command %1 (%2) ended:\n\n%3")
                             .arg(id, oneLine(command),
                                  m_background.read(id, sessionId).value_or(QString()))});
                handOverReports(sessionId);
            });
    // The watched background output (Info panel): read a few times a second while it runs;
    // another session shows its own.
    m_bgPoll.setInterval(250);
    connect(&m_bgPoll, &QTimer::timeout, this, &SessionManager::pollBackgroundOutput);
    connect(&m_background, &BackgroundProcesses::changed, this, [this] {
        if (!m_watchedBg.isEmpty())
            pollBackgroundOutput(); // it ended: the rest of its output
    });
    connect(this, &SessionManager::currentChanged, this, [this] { setWatchedBackground({}); });
    connect(this, &SessionManager::currentChanged, this, &SessionManager::permissionChanged);
    connect(this, &SessionManager::currentChanged, this, &SessionManager::questionChanged);
    connect(this, &SessionManager::currentChanged, this, &SessionManager::todosChanged);
    m_permissions.setRules(PermissionService::rulesFromJson(
        QJsonDocument::fromJson(m_store.setting(QStringLiteral("permissions.rules")).toUtf8())
            .array()));
    installTodoTool();
    installSideTools();
    installPlanTool();
    installTitleTool();
    installAgentTool();
    for (auto &tool : gitTools()) // git_status, git_diff, git_log, git_commit, …
        m_tools->add(std::move(tool));
    installBrowserTools();
    connect(this, &SessionManager::currentChanged, this, &SessionManager::contextChanged);
    connect(this, &SessionManager::runSettingsChanged, this, &SessionManager::contextChanged);
    connect(this, &SessionManager::runningChanged, this, &SessionManager::contextChanged);
    m_clock.start();
}

SessionManager::~SessionManager()
{
    for (auto it = m_runs.begin(); it != m_runs.end(); ++it)
        if (it->stream)
            it->stream->disconnect(this);
}

// --- Static helpers ----------------------------------------------------------

QString SessionManager::relativeTime(const QDateTime &t, const QDateTime &now)
{
    const qint64 secs = t.secsTo(now);
    if (secs < 60)
        return tr("now");
    if (secs < 3600)
        return tr("%1m", "minutes ago, short").arg(secs / 60);
    if (secs < qint64(24) * 3600)
        return tr("%1h", "hours ago, short").arg(secs / 3600);
    const QLocale loc; // the UI language
    if (t.date().daysTo(now.date()) < 7)
        return loc.toString(t.date(), QStringLiteral("ddd"));
    if (t.date().year() == now.date().year())
        return loc.toString(t.date(), tr("d MMM", "date format, e.g. 5 Dec"));
    return loc.toString(t.date(), tr("d MMM yyyy", "date format, e.g. 5 Dec 2026"));
}

QString SessionManager::displayPath(const QString &path)
{
    const QString home = QDir::homePath();
    const QString clean = QDir::cleanPath(path);
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    if (clean.compare(home, cs) == 0)
        return QStringLiteral("~");
    if (clean.startsWith(home + QLatin1Char('/'), cs))
        return QDir::toNativeSeparators(QStringLiteral("~") + clean.mid(home.size()));
    return QDir::toNativeSeparators(clean);
}

QString SessionManager::readBranch(const QString &projectPath)
{
    QString gitDir = projectPath + QStringLiteral("/.git");
    const QFileInfo gi(gitDir);
    if (gi.isFile()) { // worktree / submodule: "gitdir: <path>"
        QFile f(gitDir);
        if (!f.open(QIODevice::ReadOnly))
            return {};
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (!line.startsWith(QLatin1String("gitdir:")))
            return {};
        gitDir = line.mid(7).trimmed();
        if (QFileInfo(gitDir).isRelative())
            gitDir = projectPath + QLatin1Char('/') + gitDir;
    } else if (!gi.isDir()) {
        return {};
    }
    QFile head(gitDir + QStringLiteral("/HEAD"));
    if (!head.open(QIODevice::ReadOnly))
        return {};
    const QString ref = QString::fromUtf8(head.readLine()).trimmed();
    if (ref.startsWith(QLatin1String("ref: refs/heads/")))
        return ref.mid(16);
    if (ref.startsWith(QLatin1String("ref: ")))
        return ref.mid(5);
    return ref.left(7); // detached HEAD
}

QString SessionManager::titleFrom(const QString &text)
{
    QString line;
    for (const QString &l : text.split(QLatin1Char('\n'))) {
        line = l.trimmed();
        if (!line.isEmpty())
            break;
    }
    line = line.simplified();
    constexpr int kMax = 60;
    if (line.size() > kMax) {
        line = line.left(kMax);
        const qsizetype space = line.lastIndexOf(QLatin1Char(' '));
        if (space > kMax / 2)
            line = line.left(space);
        line += QChar(0x2026);
    }
    return line.isEmpty() ? tr("Untitled session") : line;
}

bool SessionManager::isCompactBoundary(const MessageRecord &m)
{
    if (m.role != QLatin1String("user"))
        return false;
    for (const auto &b : m.content)
        if (b.toObject().contains(QLatin1String("skyrix_compact")))
            return true;
    return false;
}

QList<MessageRecord> SessionManager::sinceCompaction(const QList<MessageRecord> &messages)
{
    qsizetype b = -1;
    for (qsizetype i = messages.size() - 1; i >= 0 && b < 0; --i)
        if (isCompactBoundary(messages[i]))
            b = i;
    if (b < 0)
        return messages;
    // The summary first, then the turns kept verbatim (stored before the boundary),
    // then everything after it.
    int keepFrom = 0;
    for (const auto &blk : messages[b].content)
        keepFrom = std::max(keepFrom, blk.toObject().value("skyrix_keep_from").toInt());
    QList<MessageRecord> out{messages[b]};
    if (keepFrom > 0)
        for (qsizetype i = 0; i < b; ++i)
            if (messages[i].seq >= keepFrom)
                out << messages[i];
    for (qsizetype i = b + 1; i < messages.size(); ++i)
        out << messages[i];
    return out;
}

QJsonArray SessionManager::buildHistory(const QList<MessageRecord> &allMessages,
                                        const QString &targetProvider)
{
    const QList<MessageRecord> messages = sinceCompaction(allMessages);
    auto blockType = [](const QJsonValue &b) { return b.toObject().value("type").toString(); };
    auto stripInternal = [](QJsonObject o) {
        for (const QString &k : o.keys())
            if (k.startsWith(QLatin1String("skyrix_")))
                o.remove(k);
        return o;
    };

    // Official CLIs read pictures by path themselves.
    const bool cliPictures = targetProvider == QLatin1String("claude-subscription") ||
                             targetProvider == QLatin1String("codex-subscription") ||
                             targetProvider == QLatin1String("gemini-subscription") ||
                             targetProvider == QLatin1String("opencode-subscription") ||
                             targetProvider == QLatin1String("antigravity-subscription");
    QJsonArray out;
    for (const MessageRecord &m : messages) {
        // A turn that never finished is history once the user wrote after it; as the last
        // message (Retry) the model answers again instead.
        if (&m == &messages.last() && isPartialTurn(m))
            continue;
        const bool foreign = m.role == QLatin1String("assistant") && !targetProvider.isEmpty() &&
                             m.provider != targetProvider;
        QJsonArray content;
        for (const auto &b : m.content) {
            QJsonObject o = b.toObject();
            // Claude Code (the Claude plan) takes pictures by path: it reads them itself.
            // API sources get the data (a request is being built); estimates go without it.
            // The same goes for pictures inside tool results (an MCP tool's screenshot).
            if (!cliPictures && !targetProvider.isEmpty())
                o = mapPictures(o, inlineImage);
            if (cliPictures)
                o = mapPictures(o, [](const QJsonObject &img) {
                    const QString mention = img.value("skyrix_mention").toString();
                    const QString text = mention.isEmpty()
                                             ? QStringLiteral("[Image from the tool: %1]")
                                                   .arg(img.value("skyrix_file").toString())
                                             : QStringLiteral("[Attached image: %1]")
                                                   .arg(mention.section(QLatin1Char('\t'), 0, 0));
                    return QJsonObject{{"type", "text"}, {"text", text}};
                });
            o = mapPictures(stripInternal(o), stripInternal);
            if (foreign) {
                const QString t = o.value("type").toString();
                if (t == QLatin1String("text") && !o.value("text").toString().isEmpty())
                    o = QJsonObject{{"type", "text"}, {"text", o.value("text")}};
                else if (t == QLatin1String("tool_use"))
                    o = QJsonObject{{"type", "tool_use"},
                                    {"id", o.value("id")},
                                    {"name", o.value("name")},
                                    {"input", o.value("input").toObject()}};
                else
                    continue;
            }
            content.append(o);
        }
        if (content.isEmpty())
            continue;
        if (!out.isEmpty() && m.role == QLatin1String("user")) {
            QJsonObject last = out.last().toObject();
            if (last.value("role").toString() == QLatin1String("user")) {
                QJsonArray merged = last.value("content").toArray();
                for (const auto &b : content)
                    merged.append(b);
                last.insert("content", merged);
                out[out.size() - 1] = last;
                continue;
            }
        }
        out.append(QJsonObject{{"role", m.role}, {"content", content}});
    }

    // Every tool_use must be answered by a tool_result in the next user turn.
    for (qsizetype i = 0; i < out.size(); ++i) {
        const QJsonObject msg = out[i].toObject();
        if (msg.value("role").toString() != QLatin1String("assistant"))
            continue;
        QStringList ids;
        for (const auto &b : msg.value("content").toArray())
            if (blockType(b) == QLatin1String("tool_use"))
                ids << b.toObject().value("id").toString();
        if (ids.isEmpty())
            continue;
        QJsonObject next = i + 1 < out.size() ? out[i + 1].toObject() : QJsonObject();
        const bool nextIsUser = next.value("role").toString() == QLatin1String("user");
        QJsonArray nextContent = nextIsUser ? next.value("content").toArray() : QJsonArray();
        for (const auto &b : nextContent)
            if (blockType(b) == QLatin1String("tool_result"))
                ids.removeAll(b.toObject().value("tool_use_id").toString());
        if (ids.isEmpty())
            continue;
        QJsonArray fixed;
        for (const QString &id : ids)
            fixed.append(QJsonObject{{"type", "tool_result"},
                                     {"tool_use_id", id},
                                     {"content", QStringLiteral("The tool run was interrupted.")},
                                     {"is_error", true}});
        for (const auto &b : nextContent)
            fixed.append(b);
        if (nextIsUser) {
            next.insert("content", fixed);
            out[i + 1] = next;
        } else {
            out.insert(i + 1, QJsonObject{{"role", "user"}, {"content", fixed}});
        }
    }
    return out;
}

QList<TranscriptModel::Item> SessionManager::itemsFromMessages(const QList<MessageRecord> &messages,
                                                               const ToolRegistry *tools,
                                                               const QList<int> &changeTurns,
                                                               const QString &projectRoot)
{
    QList<TranscriptModel::Item> items;
    int turn = 0;
    auto closeTurn = [&] {
        if (turn > 0 && changeTurns.contains(turn)) {
            TranscriptModel::Item c{QStringLiteral("changes")};
            c.title = QString::number(turn);
            items.append(c);
        }
    };
    QHash<QString, int> toolRows;          // tool_use id → row
    QHash<QString, QJsonArray> inputEdits; // tool_use id → the edit its input says
    auto startsTurn = [](const MessageRecord &m) {
        if (m.role != QLatin1String("user") || isCompactBoundary(m))
            return false;
        for (const auto &b : m.content) {
            const QString type = b.toObject().value("type").toString();
            if (type == QLatin1String("text") || type == QLatin1String("image"))
                return true;
        }
        return false;
    };
    for (qsizetype i = 0; i < messages.size(); ++i) {
        const MessageRecord &m = messages[i];
        if (isCompactBoundary(m)) {
            // Not a message of the user: a separator with the summary behind it. Between
            // turns it ends the one before (its changes card stays above the separator);
            // inside a turn (automatic compaction in a tool loop) the turn goes on.
            if (i + 1 >= messages.size() || startsTurn(messages[i + 1])) {
                closeTurn();
                turn = 0;
            }
            TranscriptModel::Item c{QStringLiteral("compact"), compactSummaryOf(m)};
            items.append(c);
            continue;
        }
        if (m.role == QLatin1String("user")) {
            QStringList parts;
            QStringList reports; // of subagents, each its own row
            bool results = false;
            for (const auto &b : m.content) {
                const QJsonObject o = b.toObject();
                const QString type = o.value("type").toString();
                if (type == QLatin1String("text")) {
                    if (o.contains("skyrix_mention") || o.contains("skyrix_skill") ||
                        o.contains("skyrix_hook"))
                        continue; // attached file: shown as a chip under the message
                    if (o.value("skyrix_relay").toString() == QLatin1String("agent")) {
                        reports << o.value("text").toString();
                        continue;
                    }
                    parts << o.value("text").toString();
                } else if (type == QLatin1String("tool_result")) {
                    results = true;
                    const int row = toolRows.value(o.value("tool_use_id").toString(), -1);
                    if (row < 0)
                        continue;
                    const bool failed = o.value("is_error").toBool();
                    QString meta = o.value("skyrix_meta").toString();
                    if (meta.isEmpty() && failed)
                        meta = tr("error");
                    items[row].meta = meta;
                    // Stopped by the user is no failure. The marker is the result the model got
                    // (English, whatever the language was when it was stored).
                    const bool interrupted = toolResultText(o.value("content")) ==
                                             QLatin1String("Interrupted by the user.");
                    items[row].failed = failed && !interrupted;
                    items[row].text = toolResultText(o.value("content")).left(4000);
                    // A file edit: the code it wrote (older turns: from its input).
                    if (o.contains("skyrix_patch"))
                        items[row].patch = o.value("skyrix_patch").toArray();
                    else if (!failed)
                        items[row].patch = inputEdits.value(o.value("tool_use_id").toString());
                }
            }
            const QString chips = mentionChips(m.content);
            if (!reports.isEmpty()) {
                // With tool results: they came during the turn; alone: they started one.
                if (!results && parts.isEmpty() && chips.isEmpty()) {
                    closeTurn();
                    turn = m.seq;
                }
                for (const QString &r : reports) {
                    TranscriptModel::Item a{QStringLiteral("relay"), r};
                    a.icon = QStringLiteral("agent");
                    a.title = QString::number(m.seq);
                    items.append(a);
                }
                if (parts.isEmpty() && chips.isEmpty())
                    continue;
            }
            const QString relay =
                m.content.isEmpty() ? QString()
                                    : m.content.first().toObject().value("skyrix_relay").toString();
            if (!parts.isEmpty() || !chips.isEmpty()) { // pictures alone are a message too
                closeTurn();
                turn = m.seq;
                TranscriptModel::Item u{relay.isEmpty() ? QStringLiteral("user")
                                                        : QStringLiteral("relay"),
                                        parts.join(QStringLiteral("\n\n"))};
                u.icon = relay;
                if (!relay.isEmpty())
                    u.text = u.text.mid(u.text.indexOf(QLatin1String("\n\n")) + 2);
                u.meta = chips;
                u.title = QString::number(m.seq);
                items.append(u);
            }
            continue;
        }
        for (const auto &v : m.content) {
            const QJsonObject b = v.toObject();
            const QString type = b.value("type").toString();
            if (type == QLatin1String("text")) {
                items.append({QStringLiteral("assistant"), b.value("text").toString()});
            } else if (type == QLatin1String("thinking")) {
                items.append({QStringLiteral("thinking"), b.value("thinking").toString()});
            } else if (type == QLatin1String("skyrix_tool")) {
                TranscriptModel::Item t = cliToolItem(
                    b.value("name").toString(), b.value("input").toObject(), tools, projectRoot);
                t.failed = b.value("is_error").toBool();
                if (b.value("interrupted").toBool()) { // the turn stopped while it ran
                    t.failed = false;
                    t.meta = tr("interrupted");
                } else if (t.failed) { // otherwise the lines an edit changed (cliToolItem)
                    t.meta = tr("error");
                }
                t.text = b.value("result").toString().left(4000);
                // A file edit: the code it wrote (stored, or from its input in older turns).
                if (!t.failed)
                    t.patch =
                        b.value("patch").isArray()
                            ? b.value("patch").toArray()
                            : cliEditPatch(b.value("name").toString(), b.value("input").toObject());
                items.append(t);
            } else if (type == QLatin1String("tool_use")) {
                TranscriptModel::Item t{QStringLiteral("tool")};
                const QString name = b.value("name").toString();
                t.tool = name;
                const ITool *tool = tools ? tools->find(name) : nullptr;
                const bool mcp = !tool && name.startsWith(QLatin1String("mcp__"));
                t.title = tool  ? tool->title(b.value("input").toObject())
                          : mcp ? mcpCallTitle(name)
                                : name;
                t.icon = tool ? tool->icon() : QString::fromLatin1(mcp ? "plug" : "terminal");
                t.command = shellCommandOf(name, b.value("input").toObject());
                t.meta = tr("interrupted");
                toolRows.insert(b.value("id").toString(), int(items.size()));
                inputEdits.insert(b.value("id").toString(),
                                  cliEditPatch(name, b.value("input").toObject()));
                items.append(t);
            }
        }
        if (m.stopReason == QLatin1String("max_tokens"))
            items.append({QStringLiteral("notice"), tr("The response reached the output limit.")});
        else if (m.stopReason == QLatin1String("interrupted"))
            items.append({QStringLiteral("notice"), tr("Stopped.")});
        else if (m.stopReason == QLatin1String("failed"))
            items.append({QStringLiteral("notice"), tr("The response ended unexpectedly.")});
        else if (m.stopReason == QLatin1String("closed"))
            items.append(
                {QStringLiteral("notice"), tr("Skyrix was closed while the agent was working.")});
    }
    closeTurn();
    return items;
}

QString SessionManager::shellCommandOf(const QString &tool, const QJsonObject &input)
{
    // The native shell tool and Claude Code's Bash; not background reads or kills.
    if (tool != QLatin1String("shell") && tool != QLatin1String("Bash"))
        return {};
    return input.value(QStringLiteral("command")).toString().trimmed();
}

TranscriptModel::Item SessionManager::cliToolItem(const QString &nameIn, const QJsonObject &inputIn,
                                                  const ToolRegistry *tools,
                                                  const QString &projectRoot)
{
    // Calls stored before the wrapped MCP form was understood read as the tool they called.
    QString name = nameIn;
    QJsonObject input = inputIn;
    unwrapMcpCall(&name, &input);
    TranscriptModel::Item t{QStringLiteral("tool")};
    t.command = shellCommandOf(name, input);
    t.tool = name;
    t.title = cliToolTarget(name, input, projectRoot); // the action itself is the row's label
    t.meta = cliEditMeta(name, input);                 // "+3 −1" for an edit
    // A Skyrix tool the CLI called over the bridge (mcp__skyrix__<name>): shown as Skyrix
    // shows its own, with its title and icon ("Read the page"), never as an empty row.
    if (tools && name.startsWith(QLatin1String("mcp__skyrix__")))
        if (const ITool *own = tools->find(name.mid(13))) {
            t.title = own->title(input);
            t.icon = own->icon();
            return t;
        }
    // Claude Code says WebSearch, Codex and ACP agents web_search: one name for both.
    const QString n = name.toLower().remove(QLatin1Char('_'));
    if (n == QLatin1String("read") || n == QLatin1String("readfile"))
        t.icon = QStringLiteral("eye");
    else if (n == QLatin1String("write") || n.contains(QLatin1String("edit")) ||
             n == QLatin1String("applypatch"))
        t.icon = QStringLiteral("file-diff");
    else if (n == QLatin1String("glob") || n == QLatin1String("grep") ||
             n == QLatin1String("websearch"))
        t.icon = QStringLiteral("search");
    else if (n == QLatin1String("webfetch"))
        t.icon = QStringLiteral("globe");
    else if (n == QLatin1String("ls"))
        t.icon = QStringLiteral("folder");
    else
        t.icon = QStringLiteral("terminal");
    if (n == QLatin1String("todowrite")) // the list itself shows above the composer
        t.icon = QStringLiteral("check");
    else if (n == QLatin1String("toolsearch"))
        t.icon = QStringLiteral("plug");
    else if (n == QLatin1String("task") || n == QLatin1String("agent"))
        t.icon = QStringLiteral("bot");
    else if (n == QLatin1String("exitplanmode"))
        t.icon = QStringLiteral("plan");
    else if (name.startsWith(QLatin1String("mcp__")))
        t.icon = QStringLiteral("plug");
    return t;
}

// --- Projects ----------------------------------------------------------------

std::optional<ProjectRecord> SessionManager::project(const QString &id) const
{
    for (const ProjectRecord &p : m_store.projects())
        if (p.id == id)
            return p;
    return std::nullopt;
}

QSet<QString> SessionManager::waitingSessions() const
{
    QSet<QString> waiting;
    for (auto it = m_runs.cbegin(); it != m_runs.cend(); ++it)
        if (it->awaitingApproval || it->awaitingAnswer || it->awaitingPlan) {
            waiting.insert(it.key());
            if (const auto a = m_agentRuns.constFind(it.key()); a != m_agentRuns.constEnd())
                waiting.insert(a->parentId); // its subagent waits for the user
        }
    return waiting;
}

void SessionManager::rebuildProjects()
{
    m_projectsDirty = true;
    if (m_projectsPosted)
        return;
    m_projectsPosted = true;
    QTimer::singleShot(0, this, [this] {
        m_projectsPosted = false;
        if (m_projectsDirty)
            computeProjects();
        emit projectsChanged();
    });
}

QVariantList SessionManager::projects() const
{
    if (m_projectsDirty) // asked before the posted rebuild: up to date now, notified then
        const_cast<SessionManager *>(this)->computeProjects();
    return m_projects;
}

void SessionManager::computeProjects()
{
    m_projectsDirty = false;
    m_waiting = waitingSessions();
    if (!m_runs.isEmpty() && !m_waitingCheck.isActive())
        m_waitingCheck.start();
    const QDateTime now = QDateTime::currentDateTime();
    // The sidebar's order: pinned projects (as they were pinned), then those where an agent
    // works or waits, then the rest, most recently active first.
    struct Row {
        QVariantMap map;
        qint64 pinnedAt;
        bool active;
        qint64 lastActive;
    };
    QList<Row> rows;
    for (const ProjectRecord &p : m_store.projects()) {
        if (!m_branches.contains(p.id))
            m_branches.insert(p.id, readBranch(p.path));
        QVariantList sessions;
        QDateTime lastActive = p.createdAt;
        bool active = false;
        for (const SessionRecord &s : m_store.sessions(p.id)) {
            lastActive = std::max(lastActive, s.updatedAt);
            active = active || m_runs.contains(s.id) || m_waiting.contains(s.id);
            sessions.append(QVariantMap{{"id", s.id},
                                        {"title", s.title},
                                        {"agent", s.model},
                                        {"time", relativeTime(s.updatedAt, now)},
                                        {"running", m_runs.contains(s.id)},
                                        {"sandbox", s.sandboxed()},
                                        {"waiting", m_waiting.contains(s.id)}});
        }
        rows.append({QVariantMap{{"id", p.id},
                                 {"name", p.name},
                                 {"path", QDir::toNativeSeparators(p.path)},
                                 {"displayPath", displayPath(p.path)},
                                 {"time", relativeTime(lastActive, now)},
                                 {"branch", m_branches.value(p.id)},
                                 {"expanded", p.expanded},
                                 {"pinned", p.pinnedAt > 0},
                                 {"active", active},
                                 {"lastActive", lastActive.toMSecsSinceEpoch()},
                                 {"sessions", sessions}},
                     p.pinnedAt, active, lastActive.toMSecsSinceEpoch()});
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        const int ga = a.pinnedAt > 0 ? 0 : a.active ? 1 : 2;
        const int gb = b.pinnedAt > 0 ? 0 : b.active ? 1 : 2;
        if (ga != gb)
            return ga < gb;
        return ga == 0 ? a.pinnedAt < b.pinnedAt : a.lastActive > b.lastActive;
    });
    QVariantList out;
    out.reserve(rows.size());
    for (const Row &r : std::as_const(rows))
        out.append(r.map);
    m_projects = out;
}

QString SessionManager::addProject(const QString &pathOrUrl)
{
    const QUrl url(pathOrUrl);
    QString path = url.isLocalFile() ? url.toLocalFile() : pathOrUrl;
    if (path.trimmed().isEmpty())
        return {};
    path = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    if (const auto existing = m_store.projectByPath(path)) {
        newSession(existing->id);
        return existing->id;
    }
    ProjectRecord p;
    p.id = newId();
    p.path = path;
    p.name = QFileInfo(path).fileName();
    if (p.name.isEmpty())
        p.name = QDir::toNativeSeparators(path);
    p.createdAt = QDateTime::currentDateTime();
    if (!m_store.addProject(p))
        return {};
    m_branches.remove(p.id);
    rebuildProjects();
    newSession(p.id);
    return p.id;
}

void SessionManager::removeProject(const QString &id)
{
    for (const SessionRecord &s : m_store.sessions(id))
        deleteSession(s.id);
    m_store.removeProject(id);
    m_branches.remove(id);
    if (m_currentProject == id) {
        const QList<ProjectRecord> rest = m_store.projects();
        setCurrent(rest.isEmpty() ? QString() : rest.first().id, {});
    }
    rebuildProjects();
}

void SessionManager::setExpanded(const QString &id, bool expanded)
{
    m_store.setExpanded(id, expanded);
    rebuildProjects();
}

void SessionManager::setPinned(const QString &id, bool pinned)
{
    const auto p = project(id);
    if (!p || (p->pinnedAt > 0) == pinned)
        return;
    m_store.setPinned(id, pinned ? QDateTime::currentMSecsSinceEpoch() : 0);
    rebuildProjects();
}

// --- Sessions ----------------------------------------------------------------

void SessionManager::setCurrent(const QString &projectId, const QString &sessionId)
{
    if (projectId == m_currentProject && sessionId == m_currentSession)
        return;
    m_currentProject = projectId;
    m_currentSession = sessionId;
    // After a restart the last usage still describes the context before a compaction no
    // request has followed yet: estimate from the summary, as right after compacting.
    if (!sessionId.isEmpty() && !m_compactedAt.contains(sessionId)) {
        // Only what no answer has followed yet is read: whole conversations are big.
        for (const MessageRecord &m : m_store.messagesSinceAnswer(sessionId)) {
            if (isCompactBoundary(m)) {
                m_compactedAt.insert(sessionId,
                                     estimateTokens(buildHistory(m_store.messages(sessionId)), {}));
                break;
            }
        }
    }
    m_store.setSetting(QStringLiteral("ui.project"), projectId);
    if (!m_estimatedContext.contains(sessionId))
        estimateContext(sessionId); // a session whose source never reported its context
    emit currentChanged();
    emit runningChanged();
    emit sandboxChanged();
    refreshSandbox();
}

void SessionManager::newSession(const QString &projectId)
{
    if (!project(projectId))
        return;
    m_store.setExpanded(projectId, true);
    setCurrent(projectId, {});
    rebuildProjects();
}

void SessionManager::openSession(const QString &id)
{
    const auto s = m_store.session(id);
    if (!s)
        return;
    if (!s->model.isEmpty())
        m_model = s->model;
    if (!s->effort.isEmpty())
        m_effort = s->effort;
    if (!s->permission.isEmpty())
        m_permission = effectiveMode(s->permission);
    emit runSettingsChanged();
    setCurrent(s->projectId, id);
}

void SessionManager::deleteSession(const QString &id)
{
    // Its side chat goes with it (the store removes the record).
    if (const QString side = sideIdOf(id); !side.isEmpty()) {
        interrupt(side);
        m_runs.remove(side);
        m_queues.remove(side);
        if (TranscriptModel *t = m_transcripts.take(side))
            t->deleteLater();
    }
    stopAgentsOf(id); // its subagents end with it
    interrupt(id);
    if (m_browser)
        m_browser->closeSession(id); // its own browser goes with it
    m_background.killSession(id);
    m_cliTasks.remove(id);
    m_runs.remove(id);
    if (m_queues.remove(id) > 0)
        saveQueues();
    m_limitStopped.remove(id);
    m_permissions.forgetSession(id);
    m_checkpoints.forgetSession(id);
    m_todos.remove(id);
    // Its sandbox (worktree and branch) goes with it; applied work stays in the project.
    if (const auto s = m_store.session(id); s && s->sandboxed())
        if (const auto p = project(s->projectId))
            m_sandboxSvc->discard(QDir::cleanPath(p->path),
                                  {s->worktree, s->sandboxBase, s->sandboxBranch},
                                  [](const QString &) {});
    m_sandboxChanges.remove(id);
    m_store.removeSession(id);
    if (TranscriptModel *t = m_transcripts.take(id))
        t->deleteLater();
    if (m_currentSession == id)
        setCurrent(m_currentProject, {});
    rebuildProjects();
}

void SessionManager::renameSession(const QString &id, const QString &title)
{
    auto s = m_store.session(id);
    const QString t = title.simplified();
    if (!s || t.isEmpty() || t == s->title)
        return;
    s->title = t;
    m_store.updateSession(*s);
    rebuildProjects();
}

QVariantList SessionManager::searchSessions(const QString &query) const
{
    const QString q = query.trimmed();
    const QVariantList all = projects();
    if (q.isEmpty())
        return all;
    const QStringList inText = m_store.sessionsContaining(q);
    QVariantList out;
    for (const QVariant &pv : all) {
        QVariantMap p = pv.toMap();
        QList<std::pair<int, QVariantMap>> hits;
        for (const QVariant &sv : p.value("sessions").toList()) {
            QVariantMap s = sv.toMap();
            const int score = fuzzyScore(q, s.value("title").toString());
            const bool text = inText.contains(s.value("id").toString());
            if (score < 0 && !text)
                continue;
            s.insert("match", score >= 0 ? "title" : "text");
            hits.append({score >= 0 ? score + 1000 : 0, s}); // titles before message text
        }
        if (hits.isEmpty())
            continue;
        std::stable_sort(hits.begin(), hits.end(),
                         [](const auto &a, const auto &b) { return a.first > b.first; });
        QVariantList sessions;
        for (const auto &h : std::as_const(hits))
            sessions.append(h.second);
        p.insert("sessions", sessions);
        p.insert("expanded", true);
        out.append(p);
    }
    return out;
}

QAbstractItemModel *SessionManager::transcript()
{
    if (m_currentSession.isEmpty())
        return &m_draft;
    return transcriptFor(m_currentSession);
}

namespace {

QAbstractItemModel *visibleRows(QAbstractItemModel *transcript)
{
    return static_cast<TranscriptModel *>(transcript)->visible();
}

} // namespace

QAbstractItemModel *SessionManager::transcriptView() { return visibleRows(transcript()); }
QAbstractItemModel *SessionManager::sideTranscriptView() { return visibleRows(sideTranscript()); }
QAbstractItemModel *SessionManager::watchedTranscriptView()
{
    return visibleRows(watchedTranscript());
}

TranscriptModel *SessionManager::transcriptFor(const QString &sessionId)
{
    if (TranscriptModel *t = m_transcripts.value(sessionId))
        return t;
    auto *t = new TranscriptModel(this); // parented: QML must not take ownership
    const QList<MessageRecord> messages = m_store.messages(sessionId);
    if (!m_todos.contains(sessionId)) { // asked for right after: no second read for it
        QList<QJsonArray> contents;
        for (const MessageRecord &m : messages)
            contents.append(m.content);
        m_todos.insert(sessionId, TodoList::replay(contents));
    }
    t->reset(itemsFromMessages(messages, m_tools.get(), m_checkpoints.turnsWithChanges(sessionId),
                               rootOf(sessionId)));
    m_transcripts.insert(sessionId, t);
    linkAgentRows(sessionId, t);
    return t;
}

bool SessionManager::running() const
{
    return !m_currentSession.isEmpty() && m_runs.contains(m_currentSession);
}

bool SessionManager::canRetry() const
{
    if (m_currentSession.isEmpty() || m_runs.contains(m_currentSession))
        return false;
    const QList<MessageRecord> open = m_store.messagesSinceAnswer(m_currentSession, true);
    return !open.isEmpty() && !isCompactBoundary(open.last());
}

QString SessionManager::status() const
{
    return running() ? m_runs.value(m_currentSession).status : QString();
}

qint64 SessionManager::quietMs() const
{
    const auto run = m_runs.constFind(m_currentSession);
    if (m_currentSession.isEmpty() || run == m_runs.constEnd())
        return 0;
    return run->heard.isValid() ? run->heard.elapsed() : 0;
}

double SessionManager::progress() const
{
    const auto run = m_runs.constFind(m_currentSession);
    if (m_currentSession.isEmpty() || run == m_runs.constEnd() || run->cliTools ||
        !run->called.isValid() || (!run->local && !run->compacting))
        return -1;
    const double read = run->output ? 1.0
                                    : callprogress::readFraction(run->promptTokens, readSpeed(*run),
                                                                 run->called.elapsed());
    if (run->compacting) // a summary is around a couple of thousand tokens
        return callprogress::compactFraction(read,
                                             callprogress::writeFraction(run->written / 4, 1500));
    return run->output ? -1 : read; // then the text shows how far it got
}

void SessionManager::startCall(Run &run, IProvider *provider, const ChatRequest &req)
{
    run.local = provider->isLocal();
    run.called.start();
    run.promptTokens = estimateTokens(req.messages, req.system);
    run.output = false;
    run.written = 0;
}

double SessionManager::readSpeed(const Run &run) const
{
    return m_readSpeed.value(run.provider + u'/' + run.model,
                             callprogress::defaultSpeed(run.local));
}

void SessionManager::trackCall(Run &run, const AgentEvent &e)
{
    using T = AgentEvent::Type;
    switch (e.type) {
    case T::Requesting: // sent again: reading starts over
        run.called.start();
        run.output = false;
        run.written = 0;
        return;
    case T::TextDelta:
    case T::ThinkingDelta:
        run.written += e.text.size();
        break;
    case T::BlockStart:
    case T::ThinkingProgress:
        break;
    default:
        return;
    }
    if (run.output || !run.called.isValid())
        return;
    run.output = true;
    if (const double measured = callprogress::measuredSpeed(run.promptTokens, run.called.elapsed());
        measured > 0) {
        const QString key = run.provider + u'/' + run.model;
        m_readSpeed.insert(key, m_readSpeed.contains(key)
                                    ? callprogress::blendSpeed(m_readSpeed.value(key), measured)
                                    : measured);
    }
}

bool SessionManager::waitingForModel() const
{
    const auto run = m_runs.constFind(m_currentSession);
    if (m_currentSession.isEmpty() || run == m_runs.constEnd())
        return false;
    return run->awaitingModel && !run->awaitingApproval && !run->awaitingAnswer &&
           !run->awaitingPlan;
}

// --- Run settings ------------------------------------------------------------

void SessionManager::persistRunSettings()
{
    m_store.setSetting(QStringLiteral("run.model"), m_model);
    m_store.setSetting(QStringLiteral("run.effort"), m_effort);
    m_store.setSetting(QStringLiteral("run.permission"), m_permission);
    if (m_currentSession.isEmpty())
        return;
    if (auto s = m_store.session(m_currentSession)) {
        s->model = m_model;
        s->effort = m_effort;
        s->permission = m_permission;
        if (IProvider *p = m_registry ? m_registry->providerForModel(m_model) : nullptr)
            s->provider = p->id();
        m_store.updateSession(*s);
        rebuildProjects();
    }
}

void SessionManager::setModel(const QString &model)
{
    if (model == m_model)
        return;
    m_model = model;
    persistRunSettings();
    emit runSettingsChanged();
}

void SessionManager::setEffort(const QString &effort)
{
    if (effort == m_effort)
        return;
    m_effort = effort;
    persistRunSettings();
    emit runSettingsChanged();
}

void SessionManager::setPermission(const QString &requested)
{
    const QString permission = effectiveMode(requested);
    if (permission == m_permission)
        return;
    m_permission = permission;
    persistRunSettings();
    emit runSettingsChanged();
}

QString SessionManager::effectiveMode(const QString &mode) const
{
    return mode == QLatin1String("full") && !m_fullAutoAllowed ? QStringLiteral("auto") : mode;
}

void SessionManager::setFullAutoAllowed(bool on)
{
    if (on == m_fullAutoAllowed)
        return;
    m_fullAutoAllowed = on;
    m_store.setSetting(QStringLiteral("security.allowFullAuto"),
                       on ? QStringLiteral("1") : QStringLiteral("0"));
    if (!on && m_permission == QLatin1String("full")) {
        m_permission = QStringLiteral("auto");
        persistRunSettings();
    }
    emit runSettingsChanged();
}

QString SessionManager::nickname() const
{
    return m_store.setting(QStringLiteral("user.nickname"));
}

void SessionManager::setNickname(const QString &name)
{
    const QString n = name.simplified().left(40);
    if (n == nickname())
        return;
    m_store.setSetting(QStringLiteral("user.nickname"), n);
    emit nicknameChanged();
}

QString SessionManager::nicknamePrompt(const QString &name)
{
    if (name.trimmed().isEmpty())
        return {};
    return QStringLiteral("The user's name is %1. Address them as %1 when you speak to them "
                          "directly (a greeting, a question), not in every sentence.")
        .arg(name.trimmed());
}

void SessionManager::ensureModel()
{
    if (!m_model.isEmpty() || !m_registry)
        return;
    const QList<ModelInfo> models = m_registry->allModels();
    if (models.isEmpty())
        return;
    // Not one that needs something extra (usage credits).
    const auto it = std::find_if(models.cbegin(), models.cend(),
                                 [](const ModelInfo &m) { return m.note.isEmpty(); });
    setModel(it != models.cend() ? it->id : models.first().id);
}

// --- Agent loop --------------------------------------------------------------

QString SessionManager::todoPrompt(const QString &tool)
{
    return QStringLiteral(
               "The user follows your work in the to-do list shown beside the chat. Whenever you "
               "start working on a request (changing code, investigating, building, testing), "
               "first write the steps with %1, keep exactly one step in progress and check each "
               "one off as soon as it is done, adding steps you discover on the way. Update it "
               "after every step, not in a batch at the end: when you finish a step, mark it "
               "completed and the next one in progress before you start that one. Before your "
               "final answer every step is completed or removed; a step left open makes the "
               "user think the work is still going. Skip it only for a plain answer or a "
               "one-line change.")
        .arg(tool);
}

QString SessionManager::systemPrompt(const ProjectRecord &p, const QString &mode) const
{
    QString modeText;
    if (mode == QLatin1String("plan"))
        modeText = QStringLiteral(
            "Permission mode: Plan. You can only read (read_file, list_dir, glob, grep). Do not "
            "change anything: investigate, then hand a concrete plan to the user with submit_plan. "
            "When the user approves it, the mode changes and you carry it out in the same turn.");
    else if (mode == QLatin1String("full"))
        modeText = QStringLiteral("Permission mode: Full auto. Tool calls run without asking.");
    else if (mode == QLatin1String("auto"))
        modeText = QStringLiteral("Permission mode: Auto-edit. File edits run directly; shell "
                                  "commands wait for the user's approval.");
    else
        modeText = QStringLiteral("Permission mode: Ask. File edits and shell commands wait for "
                                  "the user's approval; the user may deny a call.");
    return QStringLiteral(
               "You are Skyrix, a coding agent running inside the Skyrix Code desktop app.\n"
               "Project: %1\nProject root: %2\nOS: %3, shell: %4\nToday's date: %5\n%6\n\n"
               "Work in the project with the tools: read and search before you change code, keep "
               "edits minimal and in the existing style, and verify with the project's own build "
               "or tests when you can. Paths are relative to the project root. If the user denies "
               "a tool call, do not retry it unchanged; adjust or ask. Be concise. Answer in "
               "GitHub-flavored Markdown; put code in fenced blocks with a language tag.")
               .arg(p.name, QDir::toNativeSeparators(p.path), QSysInfo::prettyProductName(),
                    ShellTool::shellName(), QDate::currentDate().toString(Qt::ISODate), modeText) +
           projectMemoryPrompt(loadProjectMemory(p.path));
}

bool SessionManager::send(const QString &rawText, const QVariantList &attachments)
{
    const QString text = rawText.trimmed();
    if ((text.isEmpty() && attachments.isEmpty()) || m_currentProject.isEmpty())
        return false;
    if (compactCommand(text) && m_currentSession.isEmpty())
        return false;                          // nothing to compact yet
    m_relayHops.remove(m_currentSession);      // the user wrote: the agents may talk again
    m_stopHookRounds.remove(m_currentSession); // and Stop hooks may send it back again
    // "/sidechat [question]": the side chat, never a message to the main agent (nor queued).
    if (sideCommand(text)) {
        if (!openSide())
            return false;
        emit sideRequested();
        if (const QString question = text.mid(9).trimmed(); !question.isEmpty())
            sendSide(question);
        return true;
    }
    if (running() || m_sandboxBusy.contains(m_currentSession)) {
        m_queues[m_currentSession].append({newId(), text, attachments});
        saveQueues();
        emit queueChanged();
        // The agent has answered and only waits for work it left running (a build, a
        // server): the message goes now, and that work runs on.
        handOffWaitingTurn(m_currentSession);
        return true;
    }

    if (m_currentSession.isEmpty()) {
        const QDateTime now = QDateTime::currentDateTime();
        SessionRecord s;
        s.id = newId();
        s.projectId = m_currentProject;
        s.title = !text.isEmpty() ? titleFrom(text)
                                  : attachments.first().toMap().value("name").toString();
        s.model = m_model;
        if (IProvider *p = m_registry ? m_registry->providerForModel(m_model) : nullptr)
            s.provider = p->id();
        s.effort = m_effort;
        s.permission = m_permission;
        s.createdAt = now;
        s.updatedAt = now;
        if (!m_store.addSession(s))
            return false;
        transcriptFor(s.id);
        if (m_browser)
            m_browser->adoptDraft(s.id); // pages opened in the draft stay with it
        emit draftStarted(m_currentProject, s.id);
        setCurrent(m_currentProject, s.id);
        // A sandbox first (a git worktree); the message goes once it is ready.
        if (m_sandbox && sandboxAvailable() && !compactCommand(text)) {
            startSandboxed(s.id, text, attachments);
            return true;
        }
    }

    return deliver(m_currentSession, text, attachments);
}

QString SessionManager::commandsDir() const
{
    // Next to the user's skills (~/.skyrix-code/commands; dev runs use their own folder).
    const QString skills = m_skills ? m_skills->userDir() : SkillCatalog::defaultUserDir();
    return QFileInfo(skills).dir().filePath(QStringLiteral("commands"));
}

QVariantList SessionManager::slashCommandList() const
{
    const QString root = currentProjectPath();
    QVariantList out;
    for (const SlashCommand &c : slashCommands(root, commandsDir()))
        out.append(QVariantMap{{"name", c.name},
                               {"description", c.description},
                               {"argumentHint", c.argumentHint},
                               {"scope", c.scope}});
    // The project's MCP servers' prompts (prompts/list), as Claude Code names them.
    for (const McpPromptRef &p : mcpPrompts(root)) {
        QStringList hint;
        for (const QString &a : p.def.arguments)
            hint << QLatin1Char('<') + a + QLatin1Char('>');
        out.append(QVariantMap{
            {"name", p.command},
            {"description", p.def.description.isEmpty() ? p.def.title : p.def.description},
            {"argumentHint", hint.join(QLatin1Char(' '))},
            {"scope", QStringLiteral("mcp")}});
    }
    return out;
}

QList<SessionManager::McpPromptRef> SessionManager::mcpPrompts(const QString &root) const
{
    QList<McpPromptRef> out;
    if (!m_mcp || root.isEmpty())
        return out;
    const QString clean = QDir::cleanPath(root);
    for (const QVariant &v : m_mcp->servers(clean)) {
        const QString server = v.toMap().value("name").toString();
        if (McpClient *c = m_mcp->client(clean, server); c && c->state() == McpClient::State::Ready)
            for (const McpPromptDef &d : c->prompts())
                out.append({mcpToolName(server, d.name), server, d});
    }
    return out;
}

bool SessionManager::deliver(const QString &sessionId, const QString &typed,
                             const QVariantList &attachments, const QString &relayFrom)
{
    // What the user typed passes their hooks first (not relayed messages, nor a subagent's
    // task): SessionStart for a new session, then UserPromptSubmit, which may block it.
    const auto sess = m_store.session(sessionId);
    // "/mcp__server__prompt args": the server's prompt (prompts/get) is what gets sent.
    if (relayFrom.isEmpty() && sess && typed.startsWith(QLatin1String("/mcp__"))) {
        const QString command = typed.mid(1).section(QLatin1Char(' '), 0, 0);
        auto p = project(sess->projectId);
        if (p)
            p->path = rootOf(sessionId);
        for (const McpPromptRef &ref : mcpPrompts(p ? p->path : QString())) {
            if (ref.command != command)
                continue;
            McpClient *c = m_mcp->client(QDir::cleanPath(p->path), ref.server);
            const QJsonObject args = mcpPromptArguments(ref.def, typed.mid(1 + command.size()));
            for (const QString &r : ref.def.required)
                if (!args.contains(r)) {
                    addError(sessionId, tr("Missing argument"),
                             tr("/%1 needs <%2>.").arg(command, r));
                    return false;
                }
            QPointer<SessionManager> self(this);
            c->request(QStringLiteral("prompts/get"),
                       QJsonObject{{"name", ref.def.name}, {"arguments", args}},
                       [self, sessionId, attachments, command](const QJsonObject &result,
                                                               const QString &error) {
                           if (!self)
                               return;
                           const QString text = mcpPromptText(result);
                           if (!error.isEmpty() || text.isEmpty()) {
                               self->addError(sessionId, tr("MCP prompt failed"),
                                              error.isEmpty() ? tr("/%1 gave no text.").arg(command)
                                                              : error);
                               return;
                           }
                           self->deliver(sessionId, text, attachments, {});
                       });
            return true;
        }
    }
    if (!relayFrom.isEmpty() || !sess || sess->isAgent() || compactCommand(typed))
        return deliverNow(sessionId, typed, attachments, relayFrom, {});
    auto prompt = [this, sessionId, typed, attachments](const QString &startContext) {
        const bool hooked = runHooks(
            sessionId, QStringLiteral("UserPromptSubmit"), {}, QJsonObject{{"prompt", typed}},
            [this, sessionId, typed, attachments, startContext](const HookOutcome &o) {
                if (o.block) {
                    addError(sessionId, tr("Blocked by a hook"),
                             o.reason + QStringLiteral("\n\n> ") +
                                 QString(typed).replace(QLatin1Char('\n'), QStringLiteral("\n> ")));
                    return;
                }
                QStringList context{startContext, o.context};
                context.removeAll(QString());
                deliverNow(sessionId, typed, attachments, {}, context.join(QStringLiteral("\n\n")));
            });
        return hooked || deliverNow(sessionId, typed, attachments, {}, startContext);
    };
    if (m_store.messages(sessionId).isEmpty() &&
        runHooks(sessionId, QStringLiteral("SessionStart"), {},
                 QJsonObject{{"source", QStringLiteral("startup")}},
                 [prompt](const HookOutcome &o) { prompt(o.context); }))
        return true;
    return prompt({});
}

bool SessionManager::deliverNow(const QString &sessionId, const QString &typed,
                                const QVariantList &attachments, const QString &relayFrom,
                                const QString &hookContext)
{
    // "/compact [focus]" is a command, never a message to the model.
    if (compactCommand(typed))
        return compactSession(sessionId, typed.mid(8).trimmed());
    // "/name args": a custom command's prompt (.skyrix/commands, .claude/commands, user's).
    QString text = typed;
    bool command = false;
    static const QRegularExpression slash(
        QStringLiteral("^/([A-Za-z0-9][A-Za-z0-9_-]*)(?:\\s+|$)"));
    if (const auto match = slash.match(typed); match.hasMatch()) {
        const auto sess = m_store.session(sessionId);
        auto proj = sess ? project(sess->projectId) : std::nullopt;
        if (proj)
            proj->path = rootOf(sessionId);
        if (const auto c =
                findSlashCommand(match.captured(1), proj ? proj->path : QString(), commandsDir())) {
            text = expandSlashCommand(*c, typed.mid(match.capturedLength()));
            command = true;
        }
    }
    MessageRecord m;
    m.sessionId = sessionId;
    m.role = QStringLiteral("user");
    m.content = text.trimmed().isEmpty() ? QJsonArray() : textContent(text);
    // Pictures and files the user attached: with the message, as the model takes them.
    for (const QVariant &v : attachments)
        if (const QJsonObject block = attachmentBlock(attachmentFromVariant(v.toMap()));
            !block.isEmpty())
            m.content.append(block);
    if (m.content.isEmpty())
        return false;
    // What the user's hooks added (SessionStart, UserPromptSubmit): for the model only.
    if (!hookContext.trimmed().isEmpty())
        m.content.append(QJsonObject{
            {"type", "text"},
            {"text", QStringLiteral("Context from the user's hooks:\n\n") + hookContext.trimmed()},
            {"skyrix_hook", true}});
    // "@file" mentions: the agent gets the files' contents next to the message.

    if (const auto sess = m_store.session(sessionId)) {
        if (const auto proj = project(sess->projectId)) {
            // Mentions leave room in the session model's context window.
            const QString model = sess->model.isEmpty() ? m_model : sess->model;
            qint64 window = 0;
            if (m_registry)
                for (const ModelInfo &mi : m_registry->allModels())
                    if (mi.id == model)
                        window = mi.contextWindow;
            for (const MentionAttachment &a :
                 buildAttachments(proj->path, text, mentionLimitsFor(window))) {
                m.content.append(QJsonObject{
                    {"type", "text"}, {"text", a.block()}, {"skyrix_mention", mentionChip(a)}});
            }
            // "/skill-name …": the user picked a skill for this request.
            static const QRegularExpression invoke(QStringLiteral("^/([a-z0-9][a-z0-9-]*)(\\s|$)"));
            if (const auto match = invoke.match(text); !command && match.hasMatch() && m_skills)
                if (const auto skill = m_skills->find(match.captured(1), proj->path);
                    skill && skill->usable())
                    m.content.append(QJsonObject{
                        {"type", "text"},
                        {"text", QStringLiteral("Use the skill \"%1\" for this request: load it "
                                                "first, then follow its instructions.")
                                     .arg(skill->name)},
                        {"skyrix_skill", skill->name}});
        }
    }
    // The other agent of the pair wrote it: marked, shown as its message.
    if (!relayFrom.isEmpty() && !m.content.isEmpty()) {
        QJsonObject first = m.content.first().toObject();
        first.insert("skyrix_relay", relayFrom);
        m.content[0] = first;
    }
    TranscriptModel::Item item{
        relayFrom.isEmpty() ? QStringLiteral("user") : QStringLiteral("relay"), text};
    item.icon = relayFrom;
    // The heading line is for the model; the row says who wrote. A subagent's row shows
    // its heading itself.
    if (!relayFrom.isEmpty() && relayFrom != QLatin1String("agent"))
        item.text = text.mid(text.indexOf(QLatin1String("\n\n")) + 2);
    item.meta = mentionChips(m.content);
    m_limitStopped.remove(sessionId); // the user goes on by themselves
    // The agent works: the message goes into its turn, which runs on.
    if (m_runs.contains(sessionId)) {
        if (steer(sessionId, {newId(), m, item, typed, attachments, relayFrom}))
            return true;
        interrupt(sessionId, true);
        addNotice(sessionId, tr("Interrupted to send your next message."));
    }
    // Loaded before the message is stored: a transcript built afterwards (a new subagent's
    // session) would read it from the store and then show it a second time.
    TranscriptModel *transcript = transcriptFor(sessionId);
    // Reports still waiting (the last turn was stopped): before the message, in its turn.
    if (const QStringList reports = takeAgentReports(sessionId); !reports.isEmpty()) {
        MessageRecord r;
        r.sessionId = sessionId;
        r.role = QStringLiteral("user");
        r.content = reportBlocks(sessionId, reports);
        m_store.appendMessage(r);
    }
    if (!m_store.appendMessage(m))
        return false;
    estimateContext(sessionId); // until the source reports it (some only when the turn ends)
    item.title = QString::number(m.seq);
    transcript->append(item);
    touch(sessionId);
    m_runs[sessionId].turnSeq = m.seq; // startTurn keeps it
    startTurn(sessionId);
    return true;
}

bool SessionManager::canSteer(const QString &sessionId) const
{
    const auto it = m_runs.constFind(sessionId);
    if (it == m_runs.cend() || it->compacting || it->interrupted)
        return false;
    // It waits for the user: the message is the answer, so the turn makes way for it.
    if (it->awaitingApproval || it->awaitingAnswer || it->awaitingPlan)
        return false;
    // Skyrix's own agent reads it with the results of the tools that run now; an official CLI
    // takes it itself. A model that only writes has nothing to lose: it is interrupted.
    return it->inTools || (it->cliTools && it->stream);
}

bool SessionManager::steer(const QString &sessionId, Run::Steered message)
{
    if (!canSteer(sessionId))
        return false;
    Run &run = m_runs[sessionId];
    if (run.cliTools) {
        const QJsonArray sent = buildHistory({message.message}, run.provider);
        if (sent.isEmpty() ||
            !run.stream->steer(message.id, sent.first().toObject().value("content").toArray()))
            return false;
    }
    run.steered.append(std::move(message));
    saveQueues();
    if (sessionId == m_currentSession)
        emit queueChanged();
    // Whatever the turn waits for runs on in the background, so the agent reads it now.
    detachAgents(sessionId);
    if (const auto it = m_runs.constFind(sessionId); it != m_runs.cend() && it->inTools && it->job)
        it->job->moveToBackground();
    return true;
}

void SessionManager::takeSteered(const QString &sessionId, const Run::Steered &message)
{
    MessageRecord m = message.message;
    TranscriptModel *t = transcriptFor(sessionId);
    if (!m_store.appendMessage(m))
        return;
    Run &run = m_runs[sessionId];
    addChangesCard(sessionId, run.turnSeq); // what was changed before it
    run.turnSeq = m.seq;
    run.steps = 0;
    TranscriptModel::Item item = message.row;
    item.title = QString::number(m.seq);
    t->append(item);
    saveQueues();
    if (sessionId == m_currentSession)
        emit queueChanged();
    touch(sessionId);
}

void SessionManager::requeueSteered(const QString &sessionId, const Run &run)
{
    if (run.steered.isEmpty())
        return;
    QList<Queued> &q = m_queues[sessionId];
    for (qsizetype i = run.steered.size() - 1; i >= 0; --i)
        q.prepend(
            {newId(), run.steered[i].typed, run.steered[i].attachments, run.steered[i].relayFrom});
    saveQueues();
    if (sessionId == m_currentSession)
        emit queueChanged();
}

int SessionManager::lastUserTurnSeq(const QString &sessionId) const
{
    const QList<MessageRecord> history = m_store.messages(sessionId);
    for (qsizetype i = history.size() - 1; i >= 0; --i) {
        if (history[i].role != QLatin1String("user") || isCompactBoundary(history[i]))
            continue;
        for (const auto &b : history[i].content)
            if (b.toObject().value("type").toString() == QLatin1String("text"))
                return history[i].seq;
    }
    return 0;
}

QVariantList SessionManager::queue() const
{
    QVariantList out;
    // Sent into the running turn; the agent reads it at its next step.
    if (const auto it = m_runs.constFind(m_currentSession); it != m_runs.cend())
        for (const Run::Steered &s : it->steered)
            out.append(QVariantMap{{"id", s.id},
                                   {"text", s.typed},
                                   {"attachments", s.attachments},
                                   {"sending", true}});
    for (const Queued &q : m_queues.value(m_currentSession))
        out.append(QVariantMap{{"id", q.id}, {"text", q.text}, {"attachments", q.attachments}});
    return out;
}

bool SessionManager::handOffWaitingTurn(const QString &sessionId)
{
    const auto it = m_runs.constFind(sessionId);
    if (it == m_runs.cend() || it->inTools || !it->stream || !it->stream->waitingForBackground())
        return false;
    // Completes the turn (as if the work had ended); the queue then sends the next message
    // to the same agent process.
    it->stream->yieldTurn();
    return true;
}

void SessionManager::interrupt(const QString &sessionId, bool keepBackground)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return;
    it->sawError = true; // reported by the caller's notice
    it->interrupted = true;
    if (it->inTools) {
        if (QPointer<ToolJob> job = it->job) {
            job->disconnect(this);
            job->cancel();
            job->deleteLater();
        }
        finishToolPhase(sessionId, true);
        return;
    }
    if (QPointer<ProviderStream> s = it->stream) {
        if (keepBackground && s->keepsBackgroundWork()) {
            s->yieldTurn(); // like cancel(), but the agent's background work runs on
        } else {
            if (!keepBackground)
                stopAgentsOf(sessionId); // Stop: its subagents stop with it
            s->cancel();                 // finished(false) is emitted synchronously
            endCliTasks(sessionId);
        }
    } else
        onFinished(sessionId, false, {}, {}); // demo run without a stream
}

bool SessionManager::sendNow(const QString &rawText, const QVariantList &attachmentsIn)
{
    QString text = rawText.trimmed();
    QVariantList attachments = attachmentsIn;
    if (m_currentSession.isEmpty())
        return send(text, attachments);
    QList<Queued> &q = m_queues[m_currentSession];
    if (text.isEmpty() && attachments.isEmpty()) {
        if (q.isEmpty())
            return false;
        const Queued first = q.takeFirst();
        text = first.text;
        attachments = first.attachments;
        saveQueues();
        emit queueChanged();
    }
    // It has answered and only waits for background work: that turn is over. A turn at work
    // gets the message as it runs (deliverNow); only one that cannot take it is interrupted.
    if (running() && !handOffWaitingTurn(m_currentSession) &&
        (!canSteer(m_currentSession) || compactCommand(text))) {
        // Commands the agent left running in the background are not stopped with it.
        interrupt(m_currentSession, true);
        addNotice(m_currentSession, tr("Interrupted to send your next message."));
    }
    return deliver(m_currentSession, text, attachments);
}

void SessionManager::sendQueuedNow(const QString &id)
{
    QList<Queued> &q = m_queues[m_currentSession];
    for (qsizetype i = 0; i < q.size(); ++i) {
        if (q[i].id != id)
            continue;
        const Queued item = q.takeAt(i);
        saveQueues();
        emit queueChanged();
        sendNow(item.text, item.attachments);
        return;
    }
}

void SessionManager::removeQueued(const QString &id) { (void)takeQueued(id); }

QVariantMap SessionManager::takeQueued(const QString &id)
{
    QList<Queued> &q = m_queues[m_currentSession];
    for (qsizetype i = 0; i < q.size(); ++i) {
        if (q[i].id == id) {
            const Queued item = q.takeAt(i);
            saveQueues();
            emit queueChanged();
            return {{"text", item.text}, {"attachments", item.attachments}};
        }
    }
    return {};
}

void SessionManager::drainQueue(const QString &sessionId)
{
    if (m_runs.contains(sessionId) || !m_store.session(sessionId))
        return;
    QList<Queued> &q = m_queues[sessionId];
    if (q.isEmpty())
        return;
    const Queued item = q.takeFirst();
    saveQueues();
    if (sessionId == m_currentSession)
        emit queueChanged();
    deliver(sessionId, item.text, item.attachments, item.relayFrom);
}

void SessionManager::saveQueues()
{
    QJsonObject all;
    const auto add = [&all](const QString &session, const QString &text,
                            const QVariantList &attachments) {
        QJsonArray texts = all.value(session).toArray();
        texts.append(
            attachments.isEmpty()
                ? QJsonValue(text)
                : QJsonValue(QJsonObject{
                      {"text", text}, {"attachments", QJsonArray::fromVariantList(attachments)}}));
        all.insert(session, texts);
    };
    // Sent into a turn but not read yet: not lost when Skyrix is closed now.
    for (auto it = m_runs.cbegin(); it != m_runs.cend(); ++it)
        for (const Run::Steered &s : it->steered)
            add(it.key(), s.typed, s.attachments);
    for (auto it = m_queues.constBegin(); it != m_queues.constEnd(); ++it)
        for (const Queued &q : it.value())
            add(it.key(), q.text, q.attachments);
    m_store.setSetting(QStringLiteral("queues"),
                       QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)));
}

void SessionManager::retry() { retrySession(m_currentSession); }

void SessionManager::accountSwitched(const QString &provider, const QString &account)
{
    for (const QString &id : m_limitStopped.values()) {
        const auto s = m_store.session(id);
        if (!s || m_runs.contains(id)) {
            m_limitStopped.remove(id);
            continue;
        }
        if (s->provider != provider)
            continue;
        addNotice(id, tr("Continuing on %1.").arg(account));
        retrySession(id);
    }
}

void SessionManager::cliTaskEnded(const QString &sessionId, const QString &taskId, bool failed,
                                  const QString &summary)
{
    if (!m_store.session(sessionId))
        return;
    AgentEvent e;
    e.type = AgentEvent::Type::TaskFinished;
    e.taskId = taskId;
    e.text = summary;
    e.isError = failed;
    noteCliTask(sessionId, e);
    // The agent that goes on with the session does not hear it from its own CLI.
    QString output;
    for (const CliTask &t : m_cliTasks.value(sessionId))
        if (t.taskId == taskId && !t.outputPath.isEmpty())
            output = QStringLiteral(" Its output is in ") + t.outputPath;
    m_agentReports[sessionId].append(
        {taskId, QStringLiteral("A background command you started earlier ended: %1.%2")
                     .arg(summary, output)});
    handOverReports(sessionId);
}

void SessionManager::retrySession(const QString &id)
{
    if (id.isEmpty() || m_runs.contains(id))
        return;
    m_limitStopped.remove(id);
    QList<MessageRecord> history = m_store.messages(id);
    bool resume = false;
    if (!history.isEmpty() && isPartialTurn(history.last())) {
        // An agent that keeps its own conversation goes on from where it was cut off. Others
        // answer again; what the failed turn said stays.
        const auto s = m_store.session(id);
        const IProvider *p = s && m_registry ? m_registry->provider(s->provider) : nullptr;
        resume = p && p->takesNote();
        while (!history.isEmpty() && isPartialTurn(history.last()))
            history.removeLast(); // several when it was cut off more than once
    }
    if (history.isEmpty() || history.last().role != QLatin1String("user") ||
        isCompactBoundary(history.last()))
        return;
    m_runs[id].turnSeq = lastUserTurnSeq(id);
    m_runs[id].resumeTurn = resume;
    startTurn(id);
}

void SessionManager::stop()
{
    if (!running())
        return;
    const QString id = m_currentSession;
    interrupt(id);
    addNotice(id, m_queues.value(id).isEmpty() ? tr("Stopped.")
                                               : tr("Stopped. Queued messages are paused."));
}

void SessionManager::touch(const QString &sessionId)
{
    if (auto s = m_store.session(sessionId)) {
        s->updatedAt = QDateTime::currentDateTime();
        m_store.updateSession(*s);
    }
    rebuildProjects();
}

void SessionManager::addError(const QString &sessionId, const QString &title, const QString &text)
{
    TranscriptModel::Item e{QStringLiteral("error"), text};
    e.title = title;
    transcriptFor(sessionId)->append(e);
    if (sessionId == m_currentSession)
        emit runningChanged(); // canRetry may have changed
}

void SessionManager::addNotice(const QString &sessionId, const QString &text)
{
    transcriptFor(sessionId)->append({QStringLiteral("notice"), text});
}

void SessionManager::addTaskNotice(const QString &sessionId, const QString &task, bool failed)
{
    // Its own row: an icon, what happened, and the task (often a whole command) cut to
    // one line; the full text opens on hover.
    TranscriptModel::Item item;
    item.kind = QStringLiteral("notice");
    item.icon = QStringLiteral("background");
    item.title = failed ? tr("Background task failed") : tr("Background task succeeded");
    item.meta = oneLine(task);
    item.text = task.trimmed();
    item.failed = failed;
    transcriptFor(sessionId)->append(item);
}

void SessionManager::startTurn(const QString &sessionId, bool allowCompact)
{
    const auto session = m_store.session(sessionId);
    auto proj = session ? project(session->projectId) : std::nullopt;
    if (!session || !proj) {
        m_runs.remove(sessionId);
        runEnded(sessionId);
        return;
    }
    proj->path = rootOf(sessionId); // the sandbox's worktree when the session has one

    const QString model = session->model.isEmpty() ? m_model : session->model;
    // The session's provider wins when several providers list the same model id.
    IProvider *provider = nullptr;
    if (m_registry && !session->provider.isEmpty())
        if (IProvider *p = m_registry->provider(session->provider))
            for (const ModelInfo &mi : p->models())
                if (mi.id == model)
                    provider = p;
    if (!provider && m_registry && !model.isEmpty())
        provider = m_registry->providerForModel(model);
    auto fail = [&](const QString &title, const QString &text) {
        const bool wasRunning = m_runs.remove(sessionId) > 0;
        addError(sessionId, title, text);
        runEnded(sessionId);
        if (wasRunning) {
            rebuildProjects();
            if (sessionId == m_currentSession)
                emit runningChanged();
            noteSide(sessionId);
        }
    };
    if (model.isEmpty()) {
        fail(tr("No model selected"),
             tr("Connect a provider in Settings → Models, then pick a model below."));
        return;
    }
    if (!provider || !provider->isConfigured()) {
        fail(tr("Model unavailable"),
             tr("No connected provider offers `%1`. Connect one in Settings → Models, "
                "or pick another model.")
                 .arg(model));
        return;
    }

    const bool side = session->isSide();
    const QString mode = side                            ? QStringLiteral("plan")
                         : session->permission.isEmpty() ? m_permission
                                                         : effectiveMode(session->permission);
    ChatRequest req;
    req.model = model;
    if (side) { // a side chat: the main conversation, read-only, no plan-mode duties
        req.system = sidePrompt(session->parentId) +
                     QStringLiteral("\n\nProject: %1\nProject root: %2\nToday's date: %3")
                         .arg(proj->name, QDir::toNativeSeparators(proj->path),
                              QDate::currentDate().toString(Qt::ISODate));
        req.appendSystem = req.system;
    } else {
        req.system = systemPrompt(*proj, mode);
    }
    {
        QList<MessageRecord> history = m_store.messages(sessionId);
        bool noted = false;
        // The turn was cut off (another account took over, Retry): the model goes on from what it
        // did (the stored partial turn) instead of starting the request again. The note is for the
        // model only; the transcript does not show it.
        if (auto r = m_runs.find(sessionId);
            r != m_runs.end() && std::exchange(r->resumeTurn, false)) {
            QString text = QStringLiteral(
                "Your previous response was cut off before it was finished (a usage limit or the "
                "connection); the conversation now goes on. Continue exactly where you left off. "
                "Do not repeat work that is already done and do not mention the interruption.");
            // Its calls that waited for them ended with the old process; they did not.
            QStringList working;
            for (auto a = m_agentRuns.cbegin(); a != m_agentRuns.cend(); ++a)
                if (a->parentId == sessionId && a->background &&
                    a->state == QLatin1String("running"))
                    working << QStringLiteral("%1 (%2)").arg(a->handle, a->title);
            working.sort();
            if (!working.isEmpty())
                text += QStringLiteral(" These subagents you started still work, do not start "
                                       "them again; their reports arrive as messages: ") +
                        working.join(QStringLiteral(", ")) + QLatin1Char('.');
            if (provider->takesNote())
                req.note = text;
            if (!history.isEmpty() && isPartialTurn(history.last())) {
                MessageRecord note;
                note.sessionId = sessionId;
                note.role = QStringLiteral("user");
                note.content = QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}};
                history.append(note);
                noted = provider->takesNote();
            }
        }
        req.messages = buildHistory(history, provider->id());
        if (noted) // no part of the conversation, which the source recognises by its messages
            req.messages.removeLast();
    }
    // A model that cannot see pictures (as its provider reports, or DeepSeek's API, which
    // takes none) gets a note instead: the request would be refused every turn.
    {
        bool blind = provider->id() == QLatin1String("deepseek");
        for (const ModelInfo &mi : provider->models())
            if (mi.id == model && mi.visionKnown && !mi.supportsVision)
                blind = true;
        int replaced = 0;
        if (blind)
            req.messages = withoutPictures(req.messages, &replaced);
        if (replaced > 0 && !m_runs.value(sessionId).blindNoticeShown) {
            m_runs[sessionId].blindNoticeShown = true;
            addNotice(sessionId,
                      tr("%1 cannot see pictures: it gets a note in their place.").arg(model));
        }
    }
    req.effort = session->effort.isEmpty() ? m_effort : session->effort;
    const bool cliTools = provider->runsOwnTools();
    if (!cliTools && side) {
        // Reading tools only: nothing in a side chat waits for an approval or an answer.
        for (const ToolSpec &t : m_tools->specs(true))
            if (const ITool *tool = m_tools->find(t.name);
                tool && tool->kind() == ToolKind::Read && t.name != QLatin1String("ask_user") &&
                t.name != QLatin1String("todo") && !isRelayTool(t.name) && !isPlanTool(t.name) &&
                !isTitleTool(t.name))
                req.tools.append(t);
        if (const ITool *toMain = m_tools->find(QStringLiteral("send_to_main")))
            req.tools.append(toMain->spec());
    } else if (!cliTools) {
        req.system += mcpPrompt(proj->path); // reads the MCP configuration again
        req.tools = toolSpecs(proj->path, mode);
        // The first turn: the agent names the session before it answers.
        if (needsTitle(sessionId))
            if (const ITool *t = m_tools->find(QLatin1String("session_title"))) {
                req.tools.prepend(t->spec());
                if (const QString ask = titlePrompt(sessionId, t->name()); !ask.isEmpty())
                    req.system += QStringLiteral("\n\n") + ask;
            }
        // The user opened a side chat: the agents can write to each other.
        if (!sideIdOf(sessionId).isEmpty())
            if (const ITool *toSide = m_tools->find(QStringLiteral("send_to_side_chat"))) {
                req.tools.append(toSide->spec());
                req.system += QStringLiteral(
                    "\n\nThe user has a side chat open next to this session (another agent that "
                    "reads the project). Messages from it arrive as user messages starting with "
                    "\"Message from the side chat:\"; answer it with send_to_side_chat when "
                    "it asks you something.");
            }
        // Skills: names and descriptions; the agent loads one with the `skill` tool.
        // (An official CLI source has its own skills.)
        if (m_skills)
            if (const QString skills = m_skills->promptSection(QDir::cleanPath(proj->path));
                !skills.isEmpty())
                req.system += QStringLiteral("\n\n") + skills;
        // Subagents it can delegate to (a subagent itself does not delegate).
        if (!session->isAgent())
            req.system += agentsPrompt(QDir::cleanPath(proj->path));
    }
    if (session->isAgent())
        adaptAgentRequest(sessionId, req);
    // The user's name, for every agent (an official CLI takes it as appended instructions).
    if (const QString who = nicknamePrompt(nickname()); !who.isEmpty()) {
        req.system += QStringLiteral("\n\n") + who;
        if (cliTools)
            req.appendSystem +=
                (req.appendSystem.isEmpty() ? QString() : QStringLiteral("\n\n")) + who;
    }
    // The user follows the work in the to-do list beside the chat: every agent keeps one.
    if (!side && !session->isAgent()) {
        // A CLI that takes Skyrix's tools gets Skyrix's list (Claude Code no longer has
        // TodoWrite when it runs headless); one that does not keeps its own.
        const QString todos = todoPrompt(!cliTools ? QStringLiteral("the todo tool")
                                         : provider->acceptsHostTools()
                                             ? QStringLiteral("the mcp__skyrix__todo tool")
                                             : QStringLiteral("your to-do tool (TodoWrite, or your "
                                                              "plan tool)"));
        QString state = todos;
        // Its list as it stands, every turn: an agent whose context was summarized still
        // knows which steps it left open.
        if (const QString open = todoList(sessionId).openReminder(); !open.isEmpty())
            state += QStringLiteral("\n\n") + open;
        req.system += QStringLiteral("\n\n") + state;
        if (cliTools)
            req.appendSystem +=
                (req.appendSystem.isEmpty() ? QString() : QStringLiteral("\n\n")) + state;
    }
    // An official CLI gets the user's rules, Skyrix's hooks and MCP servers, and Skyrix's own
    // tools over the MCP bridge (side chat messages, browser, subagents).
    if (cliTools) {
        const QString root = QDir::cleanPath(proj->path);
        if (!side && !session->isAgent()) {
            // Skyrix's hooks (the project's once approved, the user's); .claude it reads itself.
            if (const QJsonObject s = hooksSettingsForCli(activeHooks(root), root); !s.isEmpty())
                req.settingsJson = QJsonDocument(s).toJson(QJsonDocument::Compact);
            // The user's MCP servers (Skyrix's settings); the project's .mcp.json it reads itself.
            if (m_mcp)
                if (const QJsonObject m =
                        userMcpServersForCli(loadMcpServers(root, m_mcp->userConfigPath()));
                    !m.isEmpty())
                    req.mcpConfigJson = QJsonDocument(m).toJson(QJsonDocument::Compact);
        }
        req.allowedTools = cliRules(m_permissions.rules(), QStringLiteral("allow"));
        req.disallowedTools = cliRules(m_permissions.rules(), QStringLiteral("deny"));
        if (provider->acceptsHostTools())
            offerHostTools(sessionId, req, side, mode, root);
    }
    req.sessionKey = sessionId;
    req.workingDirectory = QDir::cleanPath(proj->path);
    req.permissionMode = mode;
    for (const ModelInfo &mi : provider->models())
        if (mi.id == model && mi.maxOutputTokens > 0)
            req.maxTokens = std::min<qint64>(req.maxTokens, mi.maxOutputTokens);

    // Automatic compaction: this request would fill too much of the model's context
    // window (as the provider API reports it; unknown window = off). Official CLI
    // sources keep their own context.
    if (allowCompact && !cliTools) {
        qint64 window = 0;
        for (const ModelInfo &mi : provider->models())
            if (mi.id == model)
                window = mi.contextWindow;
        if (window > 0 && estimateTokens(req.messages, req.system) >
                              window - compactReserve(window, req.maxTokens)) {
            const QList<MessageRecord> since = sinceCompaction(m_store.messages(sessionId));
            // Keep the current turn verbatim when there is an earlier part to summarise
            // and the turn itself is not the bulk; otherwise summarise everything.
            const int turnSeq = m_runs.value(sessionId).turnSeq;
            qsizetype k = -1;
            for (qsizetype i = 0; i < since.size(); ++i)
                if (since[i].seq == turnSeq && !isCompactBoundary(since[i]))
                    k = i;
            const bool earlier = k > 1 || (k == 1 && !isCompactBoundary(since[0]));
            QList<MessageRecord> head = since, tail;
            if (earlier) {
                head = since.mid(0, k);
                tail = since.mid(k);
            }
            const bool keepTail =
                earlier && estimateTokens(buildHistory(tail, provider->id()), {}) < window / 2;
            const bool summarisable =
                !(head.size() == 1 && isCompactBoundary(head.first())) && !head.isEmpty();
            if (summarisable && startCompaction(sessionId, provider, req, keepTail ? head : since,
                                                keepTail ? turnSeq : 0, {}, true))
                return;
        }
    }

    // A continuation after tool results keeps the run (and its step count).
    Run &run = m_runs[sessionId];
    run.stream.clear();
    run.rows.clear();
    run.usage = {};
    run.callsCounted = false;
    run.sawError = false;
    run.inTools = false;
    run.model = model;
    run.provider = provider->id();
    // A local model reads the whole conversation before it answers (minutes on a slow
    // machine): the status says so and shows how far it got.
    run.local = provider->isLocal();
    run.status = run.local ? tr("Reading the conversation") : tr("Waiting for the model");
    run.awaitingModel = true;
    run.heard.start();
    run.mode = mode;
    run.cliTools = cliTools;
    run.cliToolRows.clear();
    run.cliOutput.clear();
    run.cliToolCalls.clear();
    run.interrupted = false;
    run.ctx = {QDir::cleanPath(proj->path), sessionId};
    startCall(run, provider, req);
    ProviderStream *stream = provider->stream(req, this);
    run.stream = stream;
    connect(stream, &ProviderStream::event, this,
            [this, sessionId](const AgentEvent &e) { onEvent(sessionId, e); });
    connect(
        stream, &ProviderStream::finished, this,
        [this, sessionId, stream](bool ok, const QJsonArray &content, const QString &stopReason) {
            onFinished(sessionId, ok, content, stopReason);
            stream->deleteLater();
        });
    rebuildProjects();
    if (sessionId == m_currentSession)
        emit runningChanged();
}

void SessionManager::onEvent(const QString &sessionId, const AgentEvent &e)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return;
    Run &run = *it;
    if (e.type == AgentEvent::Type::CallUsage) {
        recordCall(sessionId, run, e);
        return;
    }
    TranscriptModel *t = transcriptFor(sessionId);
    const QString before = run.status;
    const bool awaitedBefore = run.awaitingModel;
    run.heard.start();
    trackCall(run, e);
    using T = AgentEvent::Type;
    switch (e.type) {
    case T::Requesting:
        run.status = run.local ? tr("Reading the conversation") : tr("Waiting for the model");
        run.awaitingModel = true;
        break;
    case T::ThinkingProgress:
        run.status = e.usage.outputTokens > 0
                         ? tr("Thinking · %1 tokens").arg(compactCount(e.usage.outputTokens))
                         : tr("Thinking");
        run.awaitingModel = true;
        break;
    case T::Retrying: {
        const QString attempt = e.maxAttempts > 0
                                    ? tr("attempt %1 of %2").arg(e.attempt).arg(e.maxAttempts)
                                    : tr("attempt %1").arg(e.attempt);
        run.status = e.waitedMs > 0 ? tr("No response from the model for %1, trying again (%2)")
                                          .arg(minutesSeconds(e.waitedMs), attempt)
                                    : tr("The model's API failed (%1), trying again (%2)")
                                          .arg(e.text.isEmpty() ? tr("error") : e.text, attempt);
        run.awaitingModel = true;
        break;
    }
    case T::MessageStart:
        if (!e.model.isEmpty())
            run.servedModel = e.model;
        break;
    case T::BlockStart:
        if (e.blockKind == QLatin1String("text")) {
            TranscriptModel::Item a{QStringLiteral("assistant")};
            a.streaming = true;
            run.rows.insert(e.blockIndex, t->append(a));
            run.status = tr("Writing");
        } else if (e.blockKind == QLatin1String("thinking")) {
            TranscriptModel::Item th{QStringLiteral("thinking")};
            th.streaming = true;
            run.rows.insert(e.blockIndex, t->append(th));
            run.status = tr("Thinking");
        } else if (e.blockKind == QLatin1String("tool_use")) {
            run.status = tr("Preparing a tool call");
        }
        break;
    case T::TextDelta:
    case T::ThinkingDelta:
        t->appendText(run.rows.value(e.blockIndex, -1), e.text);
        if (!run.kept.isValid())
            run.kept.start();
        if (run.kept.elapsed() > kKeepTextMs) { // a long answer is kept as it grows
            run.kept.start();
            keepRow(sessionId, run, run.rows.value(e.blockIndex, -1));
        }
        break;
    case T::BlockStop:
        t->setStreaming(run.rows.value(e.blockIndex, -1), false);
        if (e.toolId.isEmpty())
            keepRow(sessionId, run, run.rows.value(e.blockIndex, -1));
        if (run.cliTools && e.toolName == QLatin1String("TodoWrite"))
            applyCliTodos(sessionId, e.input); // whole list: announcing it twice is harmless
        // A CLI model source runs the tool itself: show the call (partial stream and
        // the final message both announce it).
        if (run.cliTools && !e.toolId.isEmpty() && !run.cliToolRows.contains(e.toolId)) {
            TranscriptModel::Item item =
                cliToolItem(e.toolName, e.input, m_tools.get(), run.ctx.projectRoot);
            item.streaming = true;
            run.cliToolRows.insert(e.toolId, t->append(item));
            // A subagent whose call came over the bridge before its row.
            for (auto a = m_agentRuns.cbegin(); a != m_agentRuns.cend(); ++a)
                if (a->parentId == sessionId && a->toolId == e.toolId && a->row < 0) {
                    linkAgentRow(a.key(), run.cliToolRows.value(e.toolId));
                    break;
                }
            run.cliToolCalls.insert(e.toolId,
                                    QJsonObject{{"name", e.toolName}, {"input", e.input}});
            run.status = toolLabel(e.toolName).live;
            if (run.status.isEmpty())
                run.status = tr("Working");
            run.awaitingModel = false; // the CLI runs the tool, however long it takes
        } else if (run.cliTools && !e.toolId.isEmpty()) {
            // Told again with more of it (an ACP agent announces a call before its input is
            // known): the row shows the file and the lines the edit changed, not "+0 −0".
            const QJsonObject call{{"name", e.toolName}, {"input", e.input}};
            if (run.cliToolCalls.value(e.toolId) != call) {
                run.cliToolCalls.insert(e.toolId, call);
                t->updateCall(run.cliToolRows.value(e.toolId),
                              cliToolItem(e.toolName, e.input, m_tools.get(), run.ctx.projectRoot));
            }
        }
        if (run.cliTools && !e.toolId.isEmpty())
            keepRow(sessionId, run, run.cliToolRows.value(e.toolId, -1), e.toolId);
        break;
    case T::ToolOutput:
        // A command the CLI runs prints: the row shows it as it comes (the result replaces it).
        if (const int row = run.cliToolRows.value(e.toolId, -1); row >= 0) {
            std::shared_ptr<CommandOutput> &live = run.cliOutput[e.toolId];
            if (!live || e.replace)
                live = std::make_shared<CommandOutput>();
            live->feed(e.text);
            t->setLiveText(row, live->text());
        }
        break;
    case T::ToolResult:
        run.cliOutput.remove(e.toolId);
        if (const int row = run.cliToolRows.value(e.toolId, -1); row >= 0) {
            t->setText(row, e.text.left(4000));
            if (e.isError) // otherwise the status stays (an edit's "+3 −1")
                t->setMeta(row, tr("error"), true);
            else if (const QJsonObject call = run.cliToolCalls.value(e.toolId); !call.isEmpty())
                t->setPatch(row, cliEditPatch(call.value("name").toString(),
                                              call.value("input").toObject(), e.input));
            t->setStreaming(row, false);
            keepRow(sessionId, run, row, e.toolId);
            run.status = tr("Working");
            estimateRunningContext(sessionId, run);
        }
        break;
    case T::PermissionRequest:
        // A CLI's question to the user: the question card, the answer back to the CLI.
        if (!e.toolId.isEmpty() && e.toolName == QLatin1String("ask_user")) {
            run.cliQuestionId = e.toolId;
            run.cliQuestion = e.input;
            run.awaitingAnswer = true;
            run.status = tr("Waiting for your answer");
            notifyHooks(sessionId, tr("Skyrix is waiting for your answer"));
            if (sessionId == m_currentSession) {
                emit questionChanged();
                emit runningChanged();
            }
            break;
        }
        if (!e.toolId.isEmpty()) { // Claude Code asks; the user answers
            if (m_cliAllowed.value(sessionId).contains(cliAllowKey(e.toolName, e.input)) &&
                !cliOutside(run, e.input)) { // outside the project always asks
                cliCheckpoint(sessionId, run, e.toolName, e.input);
                if (run.stream)
                    run.stream->answerPermission(e.toolId, true, {});
                break;
            }
            // Claude Code leaving Plan mode: its plan, reviewed like Skyrix's own (a side
            // chat has no plans to approve).
            if (e.toolName == QLatin1String("ExitPlanMode")) {
                if (const auto s = m_store.session(sessionId); s && s->isSide()) {
                    if (run.stream)
                        run.stream->answerPermission(e.toolId, false,
                                                     tr("The side chat only answers questions."));
                    break;
                }
            }
            run.cliApprovals.append({e.toolId, e.toolName, e.input});
            run.awaitingApproval = true;
            run.status = e.toolName == QLatin1String("ExitPlanMode")
                             ? tr("Waiting for your review of the plan")
                             : tr("Waiting for your approval");
            if (sessionId == m_currentSession) {
                emit permissionChanged();
                emit planChanged();
            }
            break;
        }
        addNotice(sessionId,
                  tr("Claude Code was not allowed to run: %1. Switch to Auto-edit or Full "
                     "auto to let it.")
                      .arg(e.text));
        break;
    case T::UsageUpdate:
        run.usage = e.usage;
        break;
    case T::MessageStop:
        run.usage = e.usage;
        // The agent answered but its background tasks still run: the turn goes on
        // when they end (the agent is told and continues by itself).
        if (e.stopReason == QLatin1String("background_wait")) {
            run.status = e.text.isEmpty()
                             ? tr("Waiting for a background task")
                             : tr("Waiting for a background task: %1").arg(oneLine(e.text));
            run.awaitingModel = false;
            // Messages queued while it worked go now; the work runs on.
            if (!m_queues.value(sessionId).isEmpty())
                QTimer::singleShot(0, this, [this, sessionId] { handOffWaitingTurn(sessionId); });
        }
        break;
    case T::MessageTaken: {
        const auto s = std::find_if(run.steered.begin(), run.steered.end(),
                                    [&e](const Run::Steered &x) { return x.id == e.toolId; });
        if (s == run.steered.end())
            break;
        const Run::Steered taken = *s;
        run.steered.erase(s);
        // The answer up to here is a message of its own, exactly as the source counts it.
        for (int row : std::as_const(run.rows))
            t->setStreaming(row, false);
        t->flush();
        if (const QJsonArray before = e.input.value("content").toArray(); !before.isEmpty()) {
            MessageRecord m;
            m.sessionId = sessionId;
            m.role = QStringLiteral("assistant");
            m.provider = run.provider;
            m.content = before;
            m.stopReason = QStringLiteral("continued");
            m_store.finishTurn(m);
        } else {
            m_store.clearTurn(sessionId);
        }
        run.rows.clear();
        run.cliToolRows.removeIf(
            [t](QHash<QString, int>::iterator row) { return !t->at(row.value()).streaming; });
        takeSteered(sessionId, taken);
        run.status = tr("Working");
        break;
    }
    case T::TaskOutputFile:
        noteCliTask(sessionId, e);
        break;
    case T::TaskSpawned:
        noteCliTask(sessionId, e);
        if (!e.text.isEmpty()) {
            run.status = tr("Started in the background: %1").arg(oneLine(e.text));
            run.awaitingModel = false;
        }
        break;
    case T::TaskFinished:
        noteCliTask(sessionId, e);
        addTaskNotice(sessionId, e.text, e.isError);
        run.status = tr("Working");
        break;
    case T::ContextUpdate:
        if (e.usage.inputTokens > 0)
            m_store.setSetting(QStringLiteral("context.") + sessionId,
                               QString::number(e.usage.inputTokens));
        if (e.contextWindow > 0)
            m_store.setSetting(QStringLiteral("window.") +
                                   (e.model.isEmpty() ? run.model : e.model),
                               QString::number(e.contextWindow));
        if (e.contextWindow > 0 && !e.model.isEmpty() && e.model != run.model)
            m_store.setSetting(QStringLiteral("window.") + run.model,
                               QString::number(e.contextWindow));
        m_compactedAt.remove(sessionId);
        if (sessionId == m_currentSession)
            emit contextChanged();
        break;
    case T::Error:
        run.sawError = true;
        // The plan's limit ran out: another account takes over and the turn goes on there
        // once this stream has ended (no error, nothing for the user to do).
        if (e.errorType == QLatin1String("usage_limit") && !run.interrupted &&
            run.failovers < kMaxFailovers && m_limitFailover) {
            const QString account = run.stream ? run.stream->accountId() : QString();
            if (const QString to = m_limitFailover(run.provider, account); !to.isEmpty()) {
                run.failoverTo = to;
                run.status = tr("Switching to %1").arg(to);
                break;
            }
        }
        if (e.errorType == QLatin1String("usage_limit") && !run.interrupted)
            if (const auto s = m_store.session(sessionId); s && !s->isAgent() && !s->isSide())
                m_limitStopped.insert(sessionId);
        addError(sessionId, friendlyTitle(e.errorType), friendlyError(e.errorType, e.text));
        break;
    default:
        break;
    }
    if (run.status != before || run.awaitingModel != awaitedBefore) {
        if (sessionId == m_currentSession)
            emit runningChanged();
        else if (sessionId == m_watchedAgent)
            emit watchedAgentChanged();
    }
}

void SessionManager::recordCall(const QString &sessionId, Run &run, const AgentEvent &e)
{
    run.callsCounted = true;
    run.heard.start();
    if (!m_stats)
        return;
    UsageRecord r;
    r.at = QDateTime::currentDateTime();
    r.provider = run.provider;
    r.model = e.model.isEmpty() ? run.model : e.model;
    if (const auto s = m_store.session(sessionId))
        if (const auto p = project(s->projectId))
            r.project = p->path;
    r.session = sessionId;
    r.usage = e.usage;
    r.callId = e.messageId;
    r.cliSession = e.conversation;
    m_stats->recordCall(r);
}

void SessionManager::recordUsage(const QString &sessionId, const Run &run)
{
    // Tokens are billed even for stopped turns: record once per model call.
    const Usage &u = run.usage;
    if (!run.compacting)
        m_compactedAt.remove(sessionId); // a real request reports the context again
    if (run.callsCounted) {              // recorded call by call already
        if (sessionId == m_currentSession)
            emit contextChanged();
        return;
    }
    if (!m_stats || !(u.inputTokens || u.outputTokens || u.cacheReadTokens || u.cacheWriteTokens))
        return;
    UsageRecord r;
    r.at = QDateTime::currentDateTime();
    r.provider = run.provider;
    // Usage names the model that answered ("claude-opus-5-5"), not the alias asked for.
    r.model = run.servedModel.isEmpty() ? run.model : run.servedModel;
    if (const auto s = m_store.session(sessionId))
        if (const auto p = project(s->projectId))
            r.project = p->path;
    r.session = sessionId;
    r.usage = u;
    // Spend only where the provider API reports prices (e.g. OpenRouter).
    if (IProvider *p = m_registry ? m_registry->provider(run.provider) : nullptr)
        for (const ModelInfo &mi : p->models())
            if (mi.id == run.model && mi.pricingKnown)
                r.costUsd = (u.inputTokens * mi.pricing.input + u.outputTokens * mi.pricing.output +
                             u.cacheReadTokens * mi.pricing.cacheRead +
                             u.cacheWriteTokens * mi.pricing.cacheWrite) /
                            1e6;
    m_stats->record(r);
    if (sessionId == m_currentSession)
        emit contextChanged();
}

bool SessionManager::isPartialTurn(const MessageRecord &m)
{
    return m.role == QLatin1String("assistant") &&
           (m.stopReason == QLatin1String("interrupted") ||
            m.stopReason == QLatin1String("failed") || m.stopReason == QLatin1String("closed"));
}

QJsonObject SessionManager::rowBlock(const Run &run, const TranscriptModel::Item &item,
                                     const QString &toolId)
{
    if (!toolId.isEmpty()) {
        // A call the CLI ran itself: kept for display, as a finished turn keeps it.
        const QJsonObject call = run.cliToolCalls.value(toolId);
        return {{"type", "skyrix_tool"},
                {"id", toolId},
                {"name", call.value("name")},
                {"input", call.value("input")},
                {"result", item.text},
                {"is_error", item.failed},
                {"interrupted", item.streaming || item.meta == tr("interrupted")},
                {"patch", item.patch}};
    }
    if (item.text.trimmed().isEmpty())
        return {};
    if (item.kind == QLatin1String("assistant"))
        return {{"type", "text"}, {"text", item.text}};
    // Unsigned, as a CLI's turn stores it; an API would refuse it without a signature.
    if (item.kind == QLatin1String("thinking") && run.cliTools)
        return {{"type", "thinking"}, {"thinking", item.text}};
    return {};
}

void SessionManager::keepRow(const QString &sessionId, const Run &run, int row,
                             const QString &toolId)
{
    const TranscriptModel *t = transcriptFor(sessionId);
    if (row < 0 || row >= t->rowCount() || run.compacting)
        return;
    if (const QJsonObject block = rowBlock(run, t->at(row), toolId); !block.isEmpty())
        m_store.keepBlock(sessionId, row, QStringLiteral("assistant"), run.provider, block);
}

QJsonArray SessionManager::partialTurn(const QString &sessionId, const Run &run)
{
    // The rows this stream showed, in the order they appeared.
    QList<int> rows = run.rows.values();
    QHash<int, QString> toolAt; // row → CLI tool call id
    for (auto c = run.cliToolRows.cbegin(); c != run.cliToolRows.cend(); ++c) {
        rows << c.value();
        toolAt.insert(c.value(), c.key());
    }
    std::sort(rows.begin(), rows.end());
    const TranscriptModel *t = transcriptFor(sessionId);
    QJsonArray out;
    for (int row : rows) {
        if (row < 0 || row >= t->rowCount())
            continue;
        if (const QJsonObject block = rowBlock(run, t->at(row), toolAt.value(row));
            !block.isEmpty())
            out.append(block);
    }
    // Only thinking is no answer worth keeping.
    for (const auto &b : out)
        if (b.toObject().value("type").toString() != QLatin1String("thinking"))
            return out;
    return {};
}

void SessionManager::onFinished(const QString &sessionId, bool ok, const QJsonArray &content,
                                const QString &stopReason)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return;
    TranscriptModel *t = transcriptFor(sessionId);
    for (int row : it->rows)
        t->setStreaming(row, false);
    for (int row : it->cliToolRows) {
        if (t->at(row).streaming) {
            t->setMeta(row, tr("interrupted"));
            t->setStreaming(row, false);
        }
    }
    t->flush();
    recordUsage(sessionId, *it);
    if (it->local && it->output && m_registry)
        if (IProvider *p = m_registry->provider(it->provider)) {
            qint64 window = 0;
            for (const ModelInfo &mi : p->models())
                if (mi.id == it->model)
                    window = mi.contextWindow;
            if (window <= 0)
                emit localModelLoaded(p->id());
        }

    // A stopped or failed turn keeps what it said and did: without it the history would
    // jump from one message of the user to the next, and the model would forget it too.
    if (const QJsonArray kept = ok ? content : partialTurn(sessionId, *it); !kept.isEmpty()) {
        MessageRecord m;
        m.sessionId = sessionId;
        m.role = QStringLiteral("assistant");
        m.provider = it->provider;
        m.content = kept;
        m.stopReason = ok                ? stopReason
                       : it->interrupted ? QStringLiteral("interrupted")
                                         : QStringLiteral("failed");
        m_store.finishTurn(m);
        estimateContext(sessionId);
    } else {
        m_store.clearTurn(sessionId);
    }
    if (ok && stopReason == QLatin1String("tool_use")) {
        startTools(sessionId, content); // the run continues
        return;
    }
    if (!ok && continueOnOtherAccount(sessionId))
        return; // the run continues on another account

    // Subagents it waited for work on; their reports come as messages.
    if (!it->interrupted) {
        detachAgents(sessionId);
        it = m_runs.find(sessionId);
        if (it == m_runs.end())
            return;
    }
    const bool hadPrompt = !it->cliApprovals.isEmpty();
    const Run run = std::move(*it);
    m_runs.erase(it);
    requeueSteered(sessionId, run);
    if (hadPrompt && sessionId == m_currentSession)
        emit permissionChanged();
    addChangesCard(sessionId, run.turnSeq);
    if (ok && stopReason == QLatin1String("max_tokens"))
        addNotice(sessionId, tr("The response reached the output limit."));
    else if (ok && stopReason == QLatin1String("refusal"))
        addError(sessionId, tr("Declined"), tr("The model declined to answer this request."));
    else if (!ok && !run.sawError)
        addError(sessionId, tr("Request failed"), tr("The response ended unexpectedly."));

    touch(sessionId);
    if (sessionId == m_currentSession)
        emit runningChanged();
    noteSide(sessionId);
    runEnded(sessionId);
    if (sessionId == m_currentSession)
        refreshSandbox(); // the sandbox's change count follows the agent's work
    // Stop hooks may send the agent back to work (at most three times until the user writes).
    if (ok && m_stopHookRounds.value(sessionId) < kMaxStopHookRounds)
        runHooks(sessionId, QStringLiteral("Stop"), {},
                 QJsonObject{{"stop_hook_active", m_stopHookRounds.value(sessionId) > 0}},
                 [this, sessionId](const HookOutcome &o) {
                     if (!o.block || o.reason.trimmed().isEmpty())
                         return;
                     ++m_stopHookRounds[sessionId];
                     const QString text = tr("A Stop hook asks you to continue:") +
                                          QStringLiteral("\n\n") + o.reason.trimmed();
                     if (m_runs.contains(sessionId)) {
                         m_queues[sessionId].append({newId(), text, {}, QStringLiteral("hook")});
                         saveQueues();
                     } else {
                         deliverNow(sessionId, text, {}, QStringLiteral("hook"), {});
                     }
                 });

    // Reports of subagents that ended during the turn: the main agent gets them right
    // away, before the user's queue (which follows once that turn is done).
    if (ok && m_agentReports.contains(sessionId))
        QTimer::singleShot(0, this, [this, sessionId] { deliverAgentReports(sessionId); });
    // A completed turn hands over to the next queued message; a stopped or failed
    // one pauses the queue until the user acts.
    if (ok && !m_queues.value(sessionId).isEmpty())
        QTimer::singleShot(0, this, [this, sessionId] { drainQueue(sessionId); });
    else if (!ok && !run.interrupted && !m_queues.value(sessionId).isEmpty())
        addNotice(sessionId,
                  tr("Your queued messages are waiting. Press Ctrl+Enter to send the next one."));
}

bool SessionManager::continueOnOtherAccount(const QString &sessionId)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end() || it->failoverTo.isEmpty() || it->interrupted)
        return false;
    const QString to = std::exchange(it->failoverTo, QString());
    ++it->failovers;
    detachAgents(sessionId); // they work on
    it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return true;
    // What this stream showed is stored (the partial turn): the next one starts afresh.
    it->stream.clear();
    it->rows.clear();
    it->cliToolRows.clear();
    it->cliOutput.clear();
    it->cliToolCalls.clear();
    it->usage = {};
    it->callsCounted = false;
    it->failoverPending = true;
    it->resumeTurn = true;
    // Not read before the limit ran out: they follow what was done.
    for (const Run::Steered &s : std::exchange(it->steered, {}))
        takeSteered(sessionId, s);
    it->status = tr("Continuing on %1").arg(to);
    addNotice(sessionId, tr("The plan limit ran out. Switched to %1 and continuing.").arg(to));
    if (sessionId == m_currentSession)
        emit runningChanged();
    // After the failed stream is gone; Stop in between ends the run as usual.
    QTimer::singleShot(0, this, [this, sessionId] {
        auto r = m_runs.find(sessionId);
        if (r == m_runs.end() || !r->failoverPending)
            return;
        r->failoverPending = false;
        r->sawError = false;
        startTurn(sessionId);
    });
    return true;
}

// --- Tools -------------------------------------------------------------------

void SessionManager::startTools(const QString &sessionId, const QJsonArray &content)
{
    Run &run = m_runs[sessionId];
    run.stream.clear();
    run.inTools = true;
    run.awaitingModel = false;
    run.calls.clear();
    run.results = {};
    run.callIndex = -1;
    run.awaitingApproval = false;
    for (const auto &v : content) {
        const QJsonObject b = v.toObject();
        if (b.value("type").toString() == QLatin1String("tool_use"))
            run.calls.append({b.value("id").toString(), b.value("name").toString(),
                              b.value("input").toObject()});
    }
    prestartAgents(sessionId); // subagents of one response run at the same time
    nextTool(sessionId);
}

void SessionManager::nextTool(const QString &sessionId)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return;
    Run &run = *it;
    if (++run.callIndex >= run.calls.size()) {
        finishToolPhase(sessionId, false);
        return;
    }
    Run::Call &call = run.calls[run.callIndex];
    ITool *tool = toolFor(sessionId, call.name);
    TranscriptModel::Item item{QStringLiteral("tool")};
    item.title = tool ? tool->title(call.input) : call.name;
    item.tool = call.name;
    item.icon = tool ? tool->icon() : QStringLiteral("terminal");
    item.command = shellCommandOf(call.name, call.input);
    item.streaming = true;
    call.row = transcriptFor(sessionId)->append(item);
    // A subagent started with its response, before this row: the row leads to it.
    for (auto a = m_agentRuns.cbegin(); a != m_agentRuns.cend(); ++a)
        if (a->parentId == sessionId && a->callId == call.id) {
            linkAgentRow(a.key(), call.row);
            break;
        }
    if (m_agentRuns.contains(sessionId)) { // the main agent's row shows the subagent's steps
        const QString label = toolLabel(call.name).done;
        agentProgress(sessionId,
                      label.isEmpty() ? item.title : label + QLatin1Char(' ') + item.title);
    }
    if (!tool) {
        finishTool(sessionId, {tr("Unknown tool: %1").arg(call.name), true, tr("unknown tool")});
        return;
    }
    // Plan mode: the plan waits for the user's review.
    if (isPlanTool(call.name)) {
        run.awaitingPlan = true;
        run.status = tr("Waiting for your review of the plan");
        notifyHooks(sessionId, tr("Skyrix is waiting for your review of the plan"));
        if (sessionId == m_currentSession) {
            emit planChanged();
            emit runningChanged();
        }
        return;
    }
    if (call.name == QLatin1String("ask_user")) {
        if (AskUserTool::options(call.input).size() < 2 && !AskUserTool::allowsCustom(call.input)) {
            finishTool(sessionId, {tr("ask_user needs at least two options."), true, tr("error")});
            return;
        }
        run.awaitingAnswer = true;
        run.status = tr("Waiting for your answer");
        notifyHooks(sessionId, tr("Skyrix is waiting for your answer"));
        if (sessionId == m_currentSession) {
            emit questionChanged();
            emit runningChanged();
        }
        return;
    }

    // Hooks see the call first (PreToolUse): they may block it, allow it or make it ask.
    const QString callId = call.id;
    if (runHooks(sessionId, QStringLiteral("PreToolUse"), call.name,
                 QJsonObject{{"tool_input", hookToolInput(call.name, call.input)}},
                 [this, sessionId, callId](const HookOutcome &o) {
                     const auto r = m_runs.constFind(sessionId);
                     if (r == m_runs.constEnd() || !r->inTools || r->callIndex < 0 ||
                         r->callIndex >= r->calls.size() || r->calls[r->callIndex].id != callId)
                         return; // stopped meanwhile
                     if (o.block || o.decision == QLatin1String("deny")) {
                         finishTool(sessionId, {tr("Blocked by a hook: %1").arg(o.reason), true,
                                                tr("blocked")});
                         return;
                     }
                     decideTool(sessionId, o.decision);
                 })) {
        run.status = tr("Running hooks");
        return;
    }
    decideTool(sessionId, {});
}

void SessionManager::decideTool(const QString &sessionId, const QString &hookDecision)
{
    Run &run = m_runs[sessionId];
    const Run::Call &call = run.calls[run.callIndex];
    ITool *tool = toolFor(sessionId, call.name);
    PermissionService::Decision decision =
        m_permissions.decide(sessionId, *tool, call.input, run.ctx, run.mode);
    // A hook may allow what would ask, or make it ask; deny rules and Plan mode still win.
    if (decision == PermissionService::Decision::Ask && hookDecision == QLatin1String("allow"))
        decision = PermissionService::Decision::Allow;
    else if (decision == PermissionService::Decision::Allow && hookDecision == QLatin1String("ask"))
        decision = PermissionService::Decision::Ask;
    switch (decision) {
    case PermissionService::Decision::Allow:
        runTool(sessionId);
        return;
    case PermissionService::Decision::Deny:
        if (const auto *rule =
                m_permissions.matchingRule(QStringLiteral("deny"), *tool, call.input, run.ctx))
            finishTool(sessionId,
                       {tr("Blocked by the user's permission rule (deny %1 \"%2\"). Do not try "
                           "another way to do the same; tell the user what you needed instead.")
                            .arg(rule->tool,
                                 rule->pattern.isEmpty() ? QStringLiteral("*") : rule->pattern),
                        true, tr("blocked")});
        else
            finishTool(sessionId, {tr("Not allowed in Plan mode: only reading tools are available. "
                                      "Describe the change in your plan instead."),
                                   true, tr("blocked")});
        return;
    case PermissionService::Decision::Ask:
        run.awaitingApproval = true;
        run.status = tr("Waiting for your approval");
        if (shownHere(sessionId)) { // a subagent asks in the main session's window
            emit permissionChanged();
            emit runningChanged();
        }
        if (const auto a = m_agentRuns.constFind(sessionId); a != m_agentRuns.constEnd()) {
            m_runs[a->parentId].status = tr("%1 waits for your approval").arg(a->def);
            rebuildProjects(); // "needs you" on the main session
            if (a->parentId == m_currentSession)
                emit agentsChanged();
        }
        notifyHooks(sessionId,
                    tr("Skyrix needs your permission to use %1").arg(hookToolName(call.name)));
        return;
    }
}

void SessionManager::runTool(const QString &sessionId)
{
    Run &run = m_runs[sessionId];
    const Run::Call &call = run.calls[run.callIndex];
    ITool *tool = toolFor(sessionId, call.name);
    run.awaitingApproval = false;
    run.status = toolLabel(call.name).live;
    if (run.status.isEmpty())
        run.status = tr("Working");
    if (shownHere(sessionId)) {
        emit permissionChanged();
        emit runningChanged();
    }
    // Checkpoint: keep each file's state before this turn first changes it.
    if (tool->kind() == ToolKind::Edit) {
        if (run.turnSeq <= 0)
            run.turnSeq = lastUserTurnSeq(sessionId);
        for (const QString &p : tool->paths(call.input, run.ctx))
            m_checkpoints.snapshot(sessionId, run.turnSeq, p);
    }
    // Files a tool finds only while it works (a rename): kept for rewind the same way.
    ToolContext ctx = run.ctx;
    if (tool->kind() == ToolKind::Edit) {
        const int turnSeq = run.turnSeq;
        QPointer<SessionManager> self(this);
        ctx.beforeWrite = [self, sessionId, turnSeq](const QString &path) {
            if (self)
                self->m_checkpoints.snapshot(sessionId, turnSeq, path);
        };
    }
    ToolJob *job = isAgentTool(call.name) ? agentJob(sessionId, call.id, call.input)
                                          : tool->start(call.input, ctx, this);
    run.job = job;
    // A shell command prints while it runs: its row shows the output as a terminal would.
    connect(job, &ToolJob::output, this,
            [t = QPointer<TranscriptModel>(transcriptFor(sessionId)), row = call.row,
             live = std::make_shared<CommandOutput>()](const QByteArray &chunk) {
                live->feed(chunk);
                if (t)
                    t->setLiveText(row, live->text());
            });
    // After a file changed: what a language server that already runs for it now reports, so
    // the agent sees a broken build at once (nothing is started just for this).
    QString changed;
    if (m_lsp && !run.ctx.projectRoot.isEmpty() &&
        (call.name == QLatin1String("edit_file") || call.name == QLatin1String("write_file")))
        changed = resolvePath(run.ctx, call.input.value("path").toString());
    connect(
        job, &ToolJob::finished, this,
        [this, sessionId, job, changed, root = run.ctx.projectRoot](const ToolResult &r) {
            job->deleteLater();
            LspClient *lsp =
                !changed.isEmpty() && !r.isError ? m_lsp->running(root, changed) : nullptr;
            if (!lsp)
                return finishTool(sessionId, r);
            m_lsp->diagnostics(
                lsp, changed, 3000,
                [this, sessionId, r](const QList<LspDiagnostic> &list, bool fresh) {
                    ToolResult out = r;
                    QList<LspDiagnostic> errors;
                    for (const LspDiagnostic &d : list)
                        if (d.severity == 1)
                            errors << d;
                    if (fresh && !errors.isEmpty())
                        out.content +=
                            QStringLiteral(
                                "\n\nThe language server now reports %1 error(s) in this file:\n")
                                .arg(errors.size()) +
                            LspTool::formatDiagnostics(errors, 20);
                    finishTool(sessionId, out);
                });
        });
}

void SessionManager::finishTool(const QString &sessionId, const ToolResult &result)
{
    const auto it = m_runs.constFind(sessionId);
    if (it == m_runs.constEnd() || it->callIndex < 0 || it->callIndex >= it->calls.size())
        return;
    // Hooks see a successful call's result (PostToolUse); what they say goes to the model.
    const Run::Call &done = it->calls[it->callIndex];
    const QString callId = done.id;
    if (!result.isError &&
        runHooks(sessionId, QStringLiteral("PostToolUse"), done.name,
                 QJsonObject{{"tool_input", hookToolInput(done.name, done.input)},
                             {"tool_response", result.content.left(100000)}},
                 [this, sessionId, callId, result](const HookOutcome &o) {
                     const auto r = m_runs.constFind(sessionId);
                     if (r == m_runs.constEnd() || r->callIndex < 0 ||
                         r->callIndex >= r->calls.size() || r->calls[r->callIndex].id != callId)
                         return;
                     ToolResult out = result;
                     if (o.block)
                         out.content +=
                             QStringLiteral("\n\n") + tr("Hook feedback: %1").arg(o.reason);
                     if (!o.context.isEmpty())
                         out.content += QStringLiteral("\n\n") + o.context;
                     recordToolResult(sessionId, out);
                 }))
        return;
    recordToolResult(sessionId, result);
}

void SessionManager::recordToolResult(const QString &sessionId, const ToolResult &result)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end() || it->callIndex < 0 || it->callIndex >= it->calls.size())
        return;
    Run &run = *it;
    run.job.clear();
    const Run::Call &call = run.calls[run.callIndex];
    const QString text = result.content.isEmpty() ? tr("(no output)") : result.content;
    QJsonObject block{{"type", "tool_result"}, {"tool_use_id", call.id}, {"content", text}};
    if (!result.images.isEmpty()) { // pictures go with the text, stored by reference
        QJsonArray content{QJsonObject{{"type", "text"}, {"text", text}}};
        for (const auto &img : result.images)
            content.append(img);
        block.insert("content", content);
    }
    if (result.isError)
        block.insert("is_error", true);
    if (!result.meta.isEmpty())
        block.insert("skyrix_meta", result.meta); // UI only, stripped before sending
    if (!result.patch.isEmpty())
        block.insert("skyrix_patch", result.patch); // likewise
    m_store.keepBlock(sessionId, int(run.results.size()), QStringLiteral("user"), {}, block);
    run.results.append(block);
    TranscriptModel *t = transcriptFor(sessionId);
    t->setText(call.row, result.content.left(4000));
    t->setMeta(call.row, result.meta, result.isError);
    t->setPatch(call.row, result.patch);
    t->setStreaming(call.row, false);
    nextTool(sessionId);
}

void SessionManager::finishToolPhase(const QString &sessionId, bool interrupted)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end())
        return;
    Run &run = *it;
    TranscriptModel *t = transcriptFor(sessionId);
    if (interrupted) {
        stopAgentsOf(sessionId); // its subagents stop with it
        // Answer every remaining call so the stored history stays valid.
        for (qsizetype i = run.results.size(); i < run.calls.size(); ++i) {
            run.results.append(QJsonObject{{"type", "tool_result"},
                                           {"tool_use_id", run.calls[i].id},
                                           {"content", QStringLiteral("Interrupted by the user.")},
                                           {"is_error", true},
                                           {"skyrix_meta", tr("interrupted")}});
            if (run.calls[i].row >= 0) {
                t->setMeta(run.calls[i].row, tr("interrupted"));
                t->setStreaming(run.calls[i].row, false);
            }
        }
    }
    // Reports of background subagents that ended meanwhile: with the results, so the model
    // has them at its very next step.
    if (!interrupted && !run.results.isEmpty())
        for (const auto &b : reportBlocks(sessionId, takeAgentReports(sessionId)))
            run.results.append(b);
    if (!run.results.isEmpty()) {
        MessageRecord m;
        m.sessionId = sessionId;
        m.role = QStringLiteral("user");
        m.content = run.results;
        m_store.finishTurn(m);
    }
    // What the user wrote meanwhile: right after the results, so the model reads it now.
    if (!interrupted)
        for (const Run::Steered &s : std::exchange(run.steered, {}))
            takeSteered(sessionId, s);
    const bool wasAwaiting = run.awaitingApproval;
    const bool wasAsking = run.awaitingAnswer;
    run.inTools = false;
    run.awaitingApproval = false;
    run.awaitingAnswer = false;
    if (wasAsking && sessionId == m_currentSession)
        emit questionChanged();
    run.results = {};
    run.calls.clear();
    if (wasAwaiting && sessionId == m_currentSession)
        emit permissionChanged();

    if (interrupted) {
        const int turnSeq = run.turnSeq;
        const Run ended = std::move(run);
        m_runs.erase(it);
        requeueSteered(sessionId, ended);
        runEnded(sessionId);
        addChangesCard(sessionId, turnSeq);
        touch(sessionId);
        if (sessionId == m_currentSession)
            emit runningChanged();
        return;
    }
    if (++run.steps >= kMaxSteps) {
        const int turnSeq = run.turnSeq;
        m_runs.erase(it);
        runEnded(sessionId);
        addChangesCard(sessionId, turnSeq);
        // A message the user queued meanwhile is the one that continues it.
        const bool queued = !m_queues.value(sessionId).isEmpty();
        addNotice(
            sessionId,
            queued
                ? tr("Paused after %1 tool steps; your queued message continues it.").arg(kMaxSteps)
                : tr("Paused after %1 tool steps. Send a message to continue.").arg(kMaxSteps));
        touch(sessionId);
        if (sessionId == m_currentSession)
            emit runningChanged();
        if (queued)
            QTimer::singleShot(0, this, [this, sessionId] { drainQueue(sessionId); });
        return;
    }
    touch(sessionId);
    if (holdAgent(sessionId))
        return;           // a paused subagent: resume (or a message) continues it
    startTurn(sessionId); // the model sees the results and continues
}

QVariantMap SessionManager::permissionRequest() const
{
    // A subagent of this session may be the one asking.
    const QString target = approvalSession();
    const auto it = m_runs.constFind(target);
    if (it != m_runs.constEnd() && !it->cliApprovals.isEmpty() &&
        it->cliApprovals.first().tool == QLatin1String("ExitPlanMode"))
        return {}; // the plan card shows it
    if (it != m_runs.constEnd() && !it->cliApprovals.isEmpty() &&
        !isHostApproval(it->cliApprovals.first().id)) {
        const Run::CliApproval &a = it->cliApprovals.first();
        const QString n = a.tool.toLower();
        const char *kind = n == QLatin1String("bash") ? "execute"
                           : n.contains(QLatin1String("edit")) || n == QLatin1String("write")
                               ? "edit"
                           : n.startsWith(QLatin1String("web")) ? "network"
                                                                : "read";
        QString preview = a.input.value("command").toString();
        if (preview.isEmpty())
            preview = a.input.value("new_string").toString(a.input.value("content").toString());
        if (preview.isEmpty())
            preview = QString::fromUtf8(QJsonDocument(a.input).toJson(QJsonDocument::Indented));
        const QString path = a.input.value("file_path").toString();
        const bool outside =
            !path.isEmpty() &&
            !isInsideProject(it->ctx, QDir(it->ctx.projectRoot).absoluteFilePath(path));
        return {{"id", a.id},
                {"tool", a.tool},
                {"title", cliToolItem(a.tool, a.input, m_tools.get(), it->ctx.projectRoot).title},
                {"preview", preview.left(4000)},
                {"kind", QString::fromLatin1(kind)},
                {"outside", outside},
                {"session", target}};
    }
    // A Skyrix tool the CLI called waits like a call of Skyrix's own agent.
    const bool host = it != m_runs.constEnd() && !it->cliApprovals.isEmpty();
    if (!host && (target.isEmpty() || it == m_runs.constEnd() || !it->awaitingApproval ||
                  it->callIndex < 0 || it->callIndex >= it->calls.size()))
        return {};
    const Run::Call call =
        host ? Run::Call{it->cliApprovals.first().id, it->cliApprovals.first().tool,
                         it->cliApprovals.first().input}
             : it->calls[it->callIndex];
    const ITool *tool = toolFor(target, call.name);
    if (!tool)
        return {};
    bool outside = false;
    for (const QString &p : tool->paths(call.input, it->ctx))
        outside = outside || !isInsideProject(it->ctx, p);
    const char *kind = tool->kind() == ToolKind::Execute   ? "execute"
                       : tool->kind() == ToolKind::Edit    ? "edit"
                       : tool->kind() == ToolKind::Network ? "network"
                                                           : "read";
    return {{"id", call.id},
            {"tool", call.name},
            {"title", tool->title(call.input)},
            {"preview", tool->preview(call.input, it->ctx)},
            {"kind", QString::fromLatin1(kind)},
            {"outside", outside},
            {"agent", m_agentRuns.value(target).def}, // a subagent asks: its name
            {"session", target}};                     // whose call it is
}

qint64 SessionManager::contextTokens() const
{
    if (m_currentSession.isEmpty())
        return -1;
    // Right after a compaction the last usage still describes the old, long context.
    if (const auto it = m_compactedAt.constFind(m_currentSession); it != m_compactedAt.constEnd())
        return *it;
    // A source that reports its own context knows it better than the summed usage of a turn.
    if (const qint64 reported = reportedContext(m_currentSession); reported > 0)
        return reported;
    if (const qint64 last = m_store.lastContextTokens(m_currentSession); last > 0)
        return last;
    return m_estimatedContext.value(m_currentSession, -1);
}

bool SessionManager::contextEstimated() const
{
    return !m_currentSession.isEmpty() && !m_compactedAt.contains(m_currentSession) &&
           reportedContext(m_currentSession) <= 0 &&
           m_store.lastContextTokens(m_currentSession) <= 0 &&
           m_estimatedContext.value(m_currentSession) > 0;
}

void SessionManager::estimateContext(const QString &sessionId)
{
    // Only while nothing better is known: what the source reports replaces it.
    if (sessionId.isEmpty() || reportedContext(sessionId) > 0 ||
        m_store.lastContextTokens(sessionId) > 0) {
        m_estimatedContext.remove(sessionId);
        m_estimatedHistory.remove(sessionId);
        return;
    }
    const qint64 tokens = estimateTokens(buildHistory(m_store.messages(sessionId)), {});
    m_estimatedHistory.insert(sessionId, tokens);
    if (tokens <= 0 || m_estimatedContext.value(sessionId) == tokens)
        return;
    m_estimatedContext.insert(sessionId, tokens);
    if (sessionId == m_currentSession)
        emit contextChanged();
}

void SessionManager::estimateRunningContext(const QString &sessionId, const Run &run)
{
    const auto base = m_estimatedHistory.constFind(sessionId);
    if (base == m_estimatedHistory.constEnd() || reportedContext(sessionId) > 0)
        return; // reported (or known from usage): nothing to estimate
    const QJsonArray turn{
        QJsonObject{{"role", "assistant"}, {"content", partialTurn(sessionId, run)}}};
    const qint64 tokens = *base + estimateTokens(turn, {});
    if (m_estimatedContext.value(sessionId) == tokens)
        return;
    m_estimatedContext.insert(sessionId, tokens);
    if (sessionId == m_currentSession)
        emit contextChanged();
}

qint64 SessionManager::contextWindow() const
{
    if (!m_registry || m_model.isEmpty())
        return 0;
    for (const ModelInfo &m : m_registry->allModels())
        if (m.id == m_model && m.contextWindow > 0)
            return m.contextWindow;
    return reportedWindow(m_model);
}

qint64 SessionManager::reportedContext(const QString &sessionId) const
{
    return m_store.setting(QStringLiteral("context.") + sessionId).toLongLong();
}

qint64 SessionManager::reportedWindow(const QString &model) const
{
    return model.isEmpty() ? 0 : m_store.setting(QStringLiteral("window.") + model).toLongLong();
}

QVariantMap SessionManager::question() const
{
    const auto it = m_runs.constFind(m_currentSession);
    if (m_currentSession.isEmpty() || it == m_runs.constEnd() || !it->awaitingAnswer)
        return {};
    const bool cli = !it->cliQuestionId.isEmpty();
    if (!cli && (it->callIndex < 0 || it->callIndex >= it->calls.size()))
        return {};
    const QJsonObject input = cli ? it->cliQuestion : it->calls[it->callIndex].input;
    QVariantList options;
    for (const AskUserTool::Option &o : AskUserTool::options(input))
        options.append(QVariantMap{
            {"key", o.key}, {"label", o.label}, {"description", o.description}, {"tag", o.tag}});
    return {{"id", cli ? it->cliQuestionId : it->calls[it->callIndex].id},
            {"question", input.value("question").toString()},
            {"options", options},
            {"allowCustom", AskUserTool::allowsCustom(input)}};
}

void SessionManager::answerQuestion(int index, const QString &text)
{
    auto it = m_runs.find(m_currentSession);
    if (it == m_runs.end() || !it->awaitingAnswer)
        return;
    // A CLI's question: the chosen label or the user's words go back to it.
    if (!it->cliQuestionId.isEmpty()) {
        const QList<AskUserTool::Option> options = AskUserTool::options(it->cliQuestion);
        QString answer;
        if (index >= 0 && index < options.size())
            answer = options[index].label;
        else if (!text.trimmed().isEmpty() && AskUserTool::allowsCustom(it->cliQuestion))
            answer = text.trimmed();
        else
            return;
        const QString id = std::exchange(it->cliQuestionId, QString());
        it->cliQuestion = {};
        it->awaitingAnswer = false;
        it->status = tr("Working");
        if (it->stream)
            it->stream->answerPermission(id, true, answer);
        emit questionChanged();
        emit runningChanged();
        return;
    }
    const QJsonObject input = it->calls[it->callIndex].input;
    const QList<AskUserTool::Option> options = AskUserTool::options(input);
    QString content;
    QString meta;
    if (index >= 0 && index < options.size()) {
        const AskUserTool::Option &o = options[index];
        content = tr("The user chose %1: %2").arg(o.key, o.label);
        meta = o.key + QStringLiteral(" · ") + o.label;
    } else if (!text.trimmed().isEmpty() && AskUserTool::allowsCustom(input)) {
        content = tr("The user answered in their own words: %1").arg(text.trimmed());
        meta = text.trimmed().simplified();
    } else {
        return;
    }
    it->awaitingAnswer = false;
    emit questionChanged();
    finishTool(m_currentSession, {content, false, meta.left(80)});
}

void SessionManager::approve(const QString &scope)
{
    // A subagent of this session may be the one asking.
    const QString target = approvalSession();
    auto it = m_runs.find(target);
    if (it == m_runs.end() || !it->awaitingApproval)
        return;
    if (!it->cliApprovals.isEmpty()) {
        const Run::CliApproval a = it->cliApprovals.first();
        if (isHostApproval(a.id)) { // a Skyrix tool the CLI called: Skyrix's own rules
            if (scope == QLatin1String("session"))
                if (const ITool *tool = toolFor(target, a.tool))
                    m_permissions.allowForSession(target, *tool, a.input);
        } else {
            if (scope == QLatin1String("session"))
                m_cliAllowed[target].insert(cliAllowKey(a.tool, a.input));
            cliCheckpoint(target, *it, a.tool, a.input);
        }
        answerCli(target, true, {});
        return;
    }
    const Run::Call &call = it->calls[it->callIndex];
    if (scope == QLatin1String("session"))
        if (const ITool *tool = toolFor(target, call.name))
            m_permissions.allowForSession(target, *tool, call.input);
    runTool(target);
}

void SessionManager::deny()
{
    // A subagent of this session may be the one asking.
    const QString target = approvalSession();
    auto it = m_runs.find(target);
    if (it == m_runs.end() || !it->awaitingApproval)
        return;
    if (!it->cliApprovals.isEmpty()) {
        answerCli(target, false,
                  tr("The user denied this tool call. Do not retry it unchanged; ask or propose "
                     "another approach."));
        return;
    }
    it->awaitingApproval = false;
    emit permissionChanged();
    finishTool(target,
               {tr("The user denied this tool call. Do not retry it unchanged; ask or propose "
                   "another approach."),
                true, tr("denied")});
}

QString SessionManager::cliPath(const Run &run, const QJsonObject &input)
{
    const QString path = input.value("file_path").toString(input.value("notebook_path").toString());
    return path.isEmpty() ? QString()
                          : QDir::cleanPath(QDir(run.ctx.projectRoot).absoluteFilePath(path));
}

bool SessionManager::cliOutside(const Run &run, const QJsonObject &input)
{
    const QString path = cliPath(run, input);
    return !path.isEmpty() && !isInsideProject(run.ctx, path);
}

void SessionManager::cliCheckpoint(const QString &sessionId, Run &run, const QString &tool,
                                   const QJsonObject &input)
{
    // Edits get a checkpoint first, so the turn ends with a changes card and undo.
    const QString path = cliPath(run, input);
    const QString n = tool.toLower();
    if (path.isEmpty() || !(n.contains(QLatin1String("edit")) || n == QLatin1String("write")))
        return;
    if (run.turnSeq <= 0)
        run.turnSeq = lastUserTurnSeq(sessionId);
    m_checkpoints.snapshot(sessionId, run.turnSeq, path);
}

QString SessionManager::cliAllowKey(const QString &tool, const QJsonObject &input)
{
    // Commands are allowed one by one; other tools for the whole session.
    return tool.compare(QLatin1String("Bash"), Qt::CaseInsensitive) == 0
               ? tool + QLatin1Char('\n') + input.value("command").toString()
               : tool;
}

void SessionManager::answerCli(const QString &sessionId, bool allow, const QString &message)
{
    auto it = m_runs.find(sessionId);
    if (it == m_runs.end() || it->cliApprovals.isEmpty())
        return;
    const Run::CliApproval a = it->cliApprovals.takeFirst();
    it->awaitingApproval = !it->cliApprovals.isEmpty();
    it->status = it->awaitingApproval ? tr("Waiting for your approval") : tr("Working");
    if (isHostApproval(a.id)) { // a Skyrix tool waiting over the MCP bridge
        if (auto reply = it->hostReplies.take(a.id)) {
            if (allow)
                startHostTool(sessionId, a.tool, a.input, a.toolId, std::move(reply));
            else
                reply(message, true);
        }
    } else if (it->stream) {
        it->stream->answerPermission(a.id, allow, message);
    }
    if (sessionId == m_currentSession) {
        emit permissionChanged();
        emit runningChanged();
    }
}

// --- Changes, undo, rewind -----------------------------------------------------

void SessionManager::addChangesCard(const QString &sessionId, int turnSeq)
{
    if (turnSeq <= 0 || m_checkpoints.turn(sessionId, turnSeq).isEmpty())
        return;
    TranscriptModel::Item c{QStringLiteral("changes")};
    c.title = QString::number(turnSeq);
    transcriptFor(sessionId)->append(c);
}

QVariantList SessionManager::turnChanges(int turnSeq) const
{
    QVariantList out;
    if (m_currentSession.isEmpty())
        return out;
    const QString root = rootOf(m_currentSession);
    for (const CheckpointStore::Snapshot &snap : m_checkpoints.turn(m_currentSession, turnSeq)) {
        QFile f(snap.path);
        const bool exists = f.exists();
        QByteArray now;
        if (exists && f.open(QIODevice::ReadOnly))
            now = f.readAll();
        if (exists == snap.existed && now == snap.content)
            continue; // reverted or unchanged
        const QList<DiffHunk> hunks =
            diffHunks(QString::fromUtf8(snap.content), QString::fromUtf8(now));
        QVariantList hv;
        int added = 0, removed = 0;
        for (const DiffHunk &h : hunks) {
            hv.append(QVariantMap{{"display", h.display.join(QLatin1Char('\n'))},
                                  {"added", h.added},
                                  {"removed", h.removed}});
            added += h.added;
            removed += h.removed;
        }
        const ToolContext ctx{root, m_currentSession};
        out.append(QVariantMap{{"path", snap.path},
                               {"name", isInsideProject(ctx, snap.path)
                                            ? QDir(root).relativeFilePath(snap.path)
                                            : QDir::toNativeSeparators(snap.path)},
                               {"existed", snap.existed},
                               {"deleted", !exists},
                               {"added", added},
                               {"removed", removed},
                               {"hunks", hv}});
    }
    return out;
}

bool SessionManager::revertHunk(int turnSeq, const QString &path, int hunkIndex)
{
    for (const CheckpointStore::Snapshot &snap : m_checkpoints.turn(m_currentSession, turnSeq)) {
        if (snap.path != path)
            continue;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return false;
        const QString now = QString::fromUtf8(f.readAll());
        f.close();
        const QList<DiffHunk> hunks = diffHunks(QString::fromUtf8(snap.content), now);
        if (hunkIndex < 0 || hunkIndex >= hunks.size())
            return false;
        bool ok = false;
        const QString reverted = skyrix::revertHunk(now, hunks[hunkIndex], &ok);
        if (!ok || !CheckpointStore::writeState(path, true, reverted.toUtf8()))
            return false;
        ++m_changesRevision;
        emit changesRevisionChanged();
        return true;
    }
    return false;
}

bool SessionManager::revertFile(int turnSeq, const QString &path)
{
    const bool ok = m_checkpoints.restoreFile(m_currentSession, turnSeq, path);
    ++m_changesRevision;
    emit changesRevisionChanged();
    return ok;
}

void SessionManager::revertTurn(int turnSeq)
{
    for (const CheckpointStore::Snapshot &snap : m_checkpoints.turn(m_currentSession, turnSeq))
        CheckpointStore::writeState(snap.path, snap.existed, snap.content);
    ++m_changesRevision;
    emit changesRevisionChanged();
}

QVariantMap SessionManager::rewind(int seq)
{
    const QString id = m_currentSession;
    if (id.isEmpty() || seq <= 0)
        return {};
    QString text;
    QVariantList attachments;
    for (const MessageRecord &m : m_store.messages(id))
        if (m.seq == seq) {
            attachments = attachmentsOfMessage(m.content);
            for (const auto &b : m.content) {
                const QJsonObject o = b.toObject();
                // What the user typed: not the attached files of its @mentions.
                if (o.value("type").toString() == QLatin1String("text") &&
                    !o.contains(QLatin1String("skyrix_mention")) &&
                    !o.contains(QLatin1String("skyrix_skill")))
                    text += o.value("text").toString();
            }
        }
    if (m_runs.contains(id)) {
        interrupt(id);
        m_runs.remove(id);
    }
    m_checkpoints.rewind(id, seq);
    m_store.truncateFrom(id, seq);
    forgetTodos(id);
    if (TranscriptModel *t = m_transcripts.value(id))
        t->reset(itemsFromMessages(m_store.messages(id), m_tools.get(),
                                   m_checkpoints.turnsWithChanges(id), rootOf(id)));
    touch(id);
    ++m_changesRevision;
    emit changesRevisionChanged();
    emit runningChanged();
    emit contextChanged();
    return {{"text", text}, {"attachments", attachments}};
}

// --- Demo data ---------------------------------------------------------------

void SessionManager::seedDemo()
{
    const QDateTime now = QDateTime::currentDateTime();
    struct DemoSession {
        const char *id, *title, *model;
        int minutesAgo;
    };
    struct DemoProject {
        const char *id, *name, *path;
        bool expanded;
        QList<DemoSession> sessions;
    };
    const QList<DemoProject> demo = {
        {"skyrix",
         "Skyrix Code",
         "~/Desktop/Skyrix/Projects/Skyrix Code",
         true,
         {{"s-tokens", "Design system tokens", "claude-opus-5-5", 2},
          {"s-provider", "Provider registry", "claude-sonnet-5-5", 130},
          {"s-pty", "Terminal spike with ConPTY", "claude-opus-5-5", 60 * 24 * 2}}},
        {"web",
         "Skyrix Website",
         "~/Projects/skyrix-web",
         true,
         {{"s-hero", "Landing page hero", "claude-opus-5-5", 60 * 26},
          {"s-blog", "Blog MDX pipeline", "claude-haiku-5-5", 60 * 24 * 3}}},
        {"billing",
         "Billing API",
         "~/work/billing-api",
         false,
         // Folded by default; expanded it shows the latest sessions and "Show more".
         {{"s-stripe", "Stripe webhook retries", "claude-sonnet-5-5", 60 * 24 * 9},
          {"s-inv", "Invoice PDF layout", "claude-sonnet-5-5", 60 * 24 * 10},
          {"s-tax", "VAT rates per country", "claude-opus-5-5", 60 * 24 * 11},
          {"s-idem", "Idempotency keys", "claude-sonnet-5-5", 60 * 24 * 12},
          {"s-dun", "Dunning emails", "claude-haiku-5-5", 60 * 24 * 14},
          {"s-ref", "Partial refunds", "claude-sonnet-5-5", 60 * 24 * 15},
          {"s-meter", "Usage metering", "claude-opus-5-5", 60 * 24 * 18},
          {"s-curr", "Currency rounding", "claude-sonnet-5-5", 60 * 24 * 21},
          {"s-audit", "Audit log export", "claude-haiku-5-5", 60 * 24 * 25}}},
    };
    // The first demo project is a real temporary folder (changes card, branch).
    const QString demoRoot =
        QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::TempLocation) +
                        QStringLiteral("/skyrix-demo/Skyrix Code"));
    QDir(demoRoot).removeRecursively();
    QDir().mkpath(demoRoot);
    int order = 0;
    for (const DemoProject &dp : demo) {
        ProjectRecord p{QString::fromLatin1(dp.id), QString::fromLatin1(dp.name),
                        order == 0 ? demoRoot : QString::fromLatin1(dp.path),
                        now.addSecs(-86400 * 30 + order++), dp.expanded};
        m_store.addProject(p);
        for (const DemoSession &ds : dp.sessions) {
            const QDateTime at = now.addSecs(qint64(-60) * ds.minutesAgo);
            m_store.addSession({QString::fromLatin1(ds.id), p.id, QString::fromLatin1(ds.title),
                                QString::fromLatin1(ds.model), QStringLiteral("anthropic"),
                                QStringLiteral("high"), QStringLiteral("ask"), at, at});
        }
    }

    auto add = [this](const QString &session, const QString &role, const QJsonArray &content,
                      const QString &stop = {}) {
        MessageRecord m;
        m.sessionId = session;
        m.role = role;
        m.provider = QStringLiteral("anthropic");
        m.content = content;
        m.stopReason = stop;
        m_store.appendMessage(m);
    };
    // One session works in a sandbox (header badge, sidebar mark).
    if (auto rec = m_store.session(QStringLiteral("s-provider"))) {
        rec->worktree = demoRoot + QStringLiteral("-sandbox");
        rec->sandboxBase = QStringLiteral("HEAD");
        rec->sandboxBranch = QStringLiteral("skyrix/provider-registry");
        m_store.updateSession(*rec);
    }
    const QString s = QStringLiteral("s-tokens");
    // Permission rules as a user would write them.
    setPermissionRules(
        {QVariantMap{{"action", "deny"}, {"tool", "shell"}, {"pattern", "rm -rf*"}},
         QVariantMap{{"action", "deny"}, {"tool", "read"}, {"pattern", ".env*"}},
         QVariantMap{{"action", "allow"}, {"tool", "shell"}, {"pattern", "npm test*"}},
         QVariantMap{{"action", "allow"}, {"tool", "edit"}, {"pattern", "src/*"}}});
    // A side chat on another model, asked while the main agent worked.
    {
        SessionRecord side;
        side.id = QStringLiteral("s-tokens-side");
        side.projectId = QStringLiteral("skyrix");
        side.parentId = s;
        side.title = tr("Side chat");
        side.model = QStringLiteral("claude-haiku-5-5");
        side.permission = QStringLiteral("plan");
        side.createdAt = QDateTime::currentDateTime().addSecs(-90);
        side.updatedAt = side.createdAt;
        m_store.addSession(side);
        add(side.id, "user",
            textContent(
                QStringLiteral("Which file does the theme generator read the tokens from?")));
        add(side.id, "assistant",
            textContent(QStringLiteral(
                "`tools/gen_theme.py` reads **`design/tokens.json`** and writes `Theme.qml` at "
                "configure time. The main agent is changing `textMuted` there right now, so the "
                "light theme picks it up on the next configure.")),
            QStringLiteral("end_turn"));
        add(side.id, "user",
            QJsonArray{QJsonObject{
                {"type", "text"},
                {"text",
                 QStringLiteral("Message from the main agent:\n\nDone: textMuted is #8A8A8A "
                                "in the light theme now. Can you check the contrast?")},
                {"skyrix_relay", "main"}}});
        add(side.id, "assistant",
            textContent(QStringLiteral("4.6 : 1 on `bgApp`, so it passes AA for body text.")),
            QStringLiteral("end_turn"));
    }
    // The context meter with real figures: a 200k window, most of it used.
    m_store.setSetting(QStringLiteral("window.claude-opus-5-5"), QStringLiteral("200000"));
    m_store.setSetting(QStringLiteral("context.s-pty"), QStringLiteral("168400"));
    // What fills it, in the shape Claude Code reports (get_context_usage).
    {
        const auto cat = [](const char *id, const char *name, int tokens, const char *kind) {
            return QJsonObject{{"id", id}, {"name", name}, {"tokens", tokens}, {"kind", kind}};
        };
        const auto item = [](const char *a, const char *aVal, const char *b, const char *bVal,
                             int tokens) {
            return QJsonObject{{a, aVal}, {b, bVal}, {"tokens", tokens}};
        };
        const QJsonObject r{
            {"categories",
             QJsonArray{cat("system_prompt", "System prompt", 3051, "used"),
                        cat("system_tools", "System tools", 14820, "used"),
                        cat("mcp_tools", "MCP tools", 6240, "used"),
                        cat("memory_files", "Memory files", 2410, "used"),
                        cat("skills", "Skills", 1980, "used"),
                        cat("custom_agents", "Custom agents", 328, "used"),
                        cat("system_tools_deferred", "System tools (deferred)", 22748, "deferred"),
                        cat("autocompact_buffer", "Autocompact buffer", 33000, "buffer"),
                        cat("free_space", "Free space", 120400, "free")}},
            {"messageBreakdown", QJsonObject{{"userMessageTokens", 2140},
                                             {"assistantMessageTokens", 6930},
                                             {"toolCallTokens", 2210},
                                             {"toolResultTokens", 6491}}},
            {"maxTokens", 200000},
            {"autoCompactThreshold", 167000},
            {"isAutoCompactEnabled", true},
            {"model", "claude-opus-5-5"},
            {"memoryFiles",
             QJsonArray{item("path", "/demo/CLAUDE.md", "type", "Project", 1720),
                        item("path", "/demo/.claude/CLAUDE.md", "type", "User", 690)}},
            {"mcpTools", QJsonArray{item("name", "browser_navigate", "serverName", "skyrix", 1240),
                                    item("name", "browser_snapshot", "serverName", "skyrix", 1105),
                                    item("name", "query", "serverName", "postgres", 2210),
                                    item("name", "list_tables", "serverName", "postgres", 1685)}},
            {"skills",
             QJsonObject{{"skillFrontmatter",
                          QJsonArray{item("name", "frontend-design", "source", "plugin", 820),
                                     item("name", "code-review", "source", "project", 640),
                                     item("name", "release-notes", "source", "user", 520)}}}},
            {"agents", QJsonArray{item("agentType", "reviewer", "source", "project", 328)}}};
        QVariantMap d = claudecli::ContextProbe::detailFrom(r);
        d.insert("forModel", QStringLiteral("claude-opus-5-5"));
        d.insert("forTokens", qint64(-2)); // never "current": a real probe may replace it
        d.insert("at", QDateTime::currentDateTime().addSecs(-40));
        m_contextDetail.insert(QStringLiteral("s-tokens"), d);
    }
    add(s, "user",
        textContent(
            QStringLiteral("Rework the colour tokens: neutral graphite backgrounds, keep the "
                           "logo gradient only for agent activity.")));
    add(s, "assistant",
        QJsonArray{
            QJsonObject{
                {"type", "thinking"},
                {"thinking",
                 QStringLiteral("The user wants achromatic backgrounds. I should keep the "
                                "gradient as a dedicated signal token and check WCAG contrast "
                                "for muted text in all three themes.\n\n"
                                "Plan: first list every colour token in design/tokens.json and "
                                "group them by role (canvas, surfaces, text, borders, signal). "
                                "The canvas and the surfaces lose their blue tint: graphite "
                                "steps from #0A0A0A to #2A2A2A in dark, and the mirror steps "
                                "in light.\n\n"
                                "Text: primary #EDEDED, secondary #A1A1A1 and muted #7A7A7A. "
                                "Muted is the risky one; 4.5:1 is the floor for body text, so "
                                "I compute the contrast against the canvas and the raised "
                                "surface, not only the canvas.\n\n"
                                "The gradient: it marks agent activity only (the signal line, "
                                "the running dot), so it becomes signalStart / signalEnd and "
                                "every other place that used the accent gradient gets the flat "
                                "accent instead.\n\n"
                                "Then regenerate Theme.qml with tools/gen_theme.py and look at "
                                "the sidebar, the composer and a code block in both themes.")},
                {"signature", "demo"}},
            QJsonObject{
                {"type", "text"},
                {"text",
                 QStringLiteral("## Graphite palette\n\n"
                                "Backgrounds become achromatic and the brand gradient moves into "
                                "`signalStart` / `signalEnd`. Muted text at `#7A7A7A` keeps "
                                "*4.6:1* contrast on the canvas.\n\n"
                                "| Token | Dark | Contrast |\n|:------|:-----|-------:|\n"
                                "| `textPrimary` | #EDEDED | 15.8:1 |\n"
                                "| `textSecondary` | #A1A1A1 | 7.9:1 |\n"
                                "| `textMuted` | #7A7A7A | 4.6:1 |\n\n"
                                "```python\ndef contrast(a: str, b: str) -> float:\n"
                                "    la, lb = luminance(a), luminance(b)\n"
                                "    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)\n```\n")}}},
        QStringLiteral("end_turn"));
    // Real files with snapshots, so the changes card of turn 1 shows a true diff.
    {
        const QString root = demoRoot;
        const QString tokens = root + QStringLiteral("/design/tokens.json");
        const QString theme = root + QStringLiteral("/tools/gen_theme.py");
        QDir().mkpath(root + QStringLiteral("/design"));
        QDir().mkpath(root + QStringLiteral("/tools"));
        CheckpointStore::writeState(
            tokens, true,
            "{\n  \"bgApp\": \"#0B1220\",\n  \"bgSidebar\": \"#0F172A\",\n"
            "  \"textMuted\": \"#64748B\",\n  \"accent\": \"#3B8BFF\"\n}\n");
        CheckpointStore::writeState(
            root + QStringLiteral("/README.md"), true,
            "# Skyrix Code\n\nNative desktop workbench for coding agents.\n\n"
            "## Build\n\n```sh\ncmake --preset dev && cmake --build --preset dev && ctest --preset "
            "dev "
            "--output-on-failure\n```\n\n"
            "1. Configure the build\n2. Build it\n3. Run the tests\n\n"
            "## Layout\n\n- `src/core` services\n- `src/ui/qml` interface\n- [ ] Terminal panel\n"
            "- [x] Files panel\n\n> Colour appears only as the signal.\n");
        CheckpointStore::writeState(
            root + QStringLiteral("/design/mark.svg"), true,
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"320\" height=\"200\">"
            "<defs><linearGradient id=\"g\" x1=\"0\" x2=\"1\"><stop offset=\"0\" "
            "stop-color=\"#3B8BFF\"/><stop offset=\"1\" stop-color=\"#2EC5F0\"/></linearGradient>"
            "</defs><rect width=\"320\" height=\"200\" rx=\"18\" fill=\"#141414\"/>"
            "<rect x=\"40\" y=\"98\" width=\"240\" height=\"4\" rx=\"2\" "
            "fill=\"url(#g)\"/></svg>\n");
        CheckpointStore::writeState(root + QStringLiteral("/src/main.cpp"), true,
                                    "#include <QGuiApplication>\n\n// Skyrix Code entry point.\n"
                                    "int main(int argc, char *argv[])\n{\n"
                                    "    QGuiApplication app(argc, argv);\n"
                                    "    const QString name = QStringLiteral(\"Skyrix\");\n"
                                    "    if (argc > 1)\n        return 2;\n"
                                    "    return app.exec();\n}\n");
        CheckpointStore::writeState(root + QStringLiteral("/src/app/SessionManager.cpp"), true,
                                    "// demo\n");
        // Long enough to scroll: a long file and many notes.
        {
            QByteArray longFile;
            for (int i = 1; i <= 400; ++i)
                longFile += "int value" + QByteArray::number(i) + " = " +
                            QByteArray::number(i * 7) + "; // line " + QByteArray::number(i) + "\n";
            CheckpointStore::writeState(root + QStringLiteral("/src/values.cpp"), true, longFile);
            CheckpointStore::writeState(root + QStringLiteral("/docs/values.txt"), true, longFile);
            // A big source file (~6000 lines) for responsiveness checks.
            QByteArray big;
            for (int i = 1; i <= 750; ++i)
                big += "// Handles request " + QByteArray::number(i) +
                       " and reports what happened.\n"
                       "static int handle" +
                       QByteArray::number(i) +
                       "(const QString &name, int count)\n{\n"
                       "    if (name.isEmpty() || count < 0)\n        return -1;\n"
                       "    const double ratio = count * 0." +
                       QByteArray::number(i % 97 + 1) +
                       ";\n    return int(ratio) + name.size(); // \"done\"\n}\n";
            CheckpointStore::writeState(root + QStringLiteral("/src/big.cpp"), true, big);
            CheckpointStore::writeState(root + QStringLiteral("/docs/big.txt"), true, big);
            QDir().mkpath(root + QStringLiteral("/docs"));
            for (int i = 1; i <= 40; ++i)
                CheckpointStore::writeState(
                    root + QStringLiteral("/docs/note-%1.md").arg(i, 2, 10, QLatin1Char('0')), true,
                    "# Note\n");
        }
        // A real repository when git is installed, so the Files panel shows git status.
        const QString git = QStandardPaths::findExecutable(QStringLiteral("git"));
        auto runGit = [&](const QStringList &args) {
            QProcess p;
            p.setWorkingDirectory(root);
            p.start(git, args);
            return p.waitForFinished(10000) && p.exitCode() == 0;
        };
        const bool repo = !git.isEmpty() && runGit({"init", "-q", "-b", "main"}) &&
                          runGit({"add", "."}) &&
                          runGit({"-c", "user.name=Skyrix", "-c", "user.email=demo@skyrix.invalid",
                                  "commit", "-q", "-m", "Initial"});
        if (!repo) {
            QDir().mkpath(root + QStringLiteral("/.git"));
            CheckpointStore::writeState(root + QStringLiteral("/.git/HEAD"), true,
                                        "ref: refs/heads/main\n");
        }
        QFile::remove(theme);
        m_checkpoints.snapshot(s, 1, tokens);
        m_checkpoints.snapshot(s, 1, theme);
        CheckpointStore::writeState(
            tokens, true,
            "{\n  \"bgApp\": \"#0D0D0D\",\n  \"bgSidebar\": \"#090909\",\n"
            "  \"textMuted\": \"#7A7A7A\",\n  \"signalStart\": \"#3B8BFF\",\n"
            "  \"signalEnd\": \"#2EC5F0\"\n}\n");
        CheckpointStore::writeState(theme, true,
                                    "import json, sys\n\ndef main(src, dst):\n"
                                    "    tokens = json.load(open(src))\n");
    }
    // A compaction boundary (separator with the summary).
    add(s, "user",
        QJsonArray{QJsonObject{
            {"type", "text"},
            {"text", QStringLiteral("Summary of the earlier part.")},
            {"skyrix_compact", true},
            {"skyrix_summary",
             QStringLiteral(
                 "**Requests.** Tune the dark theme tokens for contrast.\n\n"
                 "**Files.** `design/tokens.json` (colours), `tools/gen_theme.py` "
                 "(generator).\n\n**Current state.** Dark theme checked; light theme next.")}}});
    {
        // A message with @mentions (chips under the bubble).
        QJsonArray c = textContent(QStringLiteral(
            "Now check the light theme too, @design/tokens.json and @tools/gen_theme.py:20-48."));
        c.append(
            QJsonObject{{"type", "text"},
                        {"text", QStringLiteral("<file path=\"design/tokens.json\">\n{}\n</file>")},
                        {"skyrix_mention", QStringLiteral("design/tokens.json\t\tfile\t")}});
        c.append(QJsonObject{
            {"type", "text"},
            {"text", QStringLiteral("<file path=\"tools/gen_theme.py\" lines=\"20-48\">\n</file>")},
            {"skyrix_mention", QStringLiteral("tools/gen_theme.py\t20-48\tfile\t")}});
        add(s, "user", c);
    }
    {
        // A screenshot with a question (a picture above the bubble).
        QImage shot(640, 400, QImage::Format_RGB32);
        {
            QPainter p(&shot);
            QLinearGradient g(0, 0, 640, 400);
            g.setColorAt(0, QColor(0x14, 0x14, 0x14));
            g.setColorAt(1, QColor(0x1f, 0x3a, 0x5f));
            p.fillRect(shot.rect(), g);
            p.fillRect(QRect(40, 40, 560, 36), QColor(0x2b, 0x2b, 0x2b));
            p.fillRect(QRect(40, 100, 360, 240), QColor(0x1a, 0x1a, 0x1a));
            p.fillRect(QRect(420, 100, 180, 240), QColor(0x3b, 0x8b, 0xff));
        }
        const Attachment a = prepareImage(shot, QStringLiteral("light-theme.png"),
                                          QDir::temp().filePath(QStringLiteral("skyrix-demo")));
        QJsonArray c =
            textContent(QStringLiteral("The sidebar looks off in the light theme, see?"));
        if (a.error.isEmpty())
            c.append(attachmentBlock(a));
        add(s, "user", c);
    }
    m_transcripts.clear();
    addError(s, friendlyTitle(QStringLiteral("overloaded_error")),
             friendlyError(QStringLiteral("overloaded_error"), {}));
    // A turn frozen mid-stream, so screenshots show the live state.
    const QString live = QStringLiteral("s-provider");
    add(live, "user",
        textContent(
            QStringLiteral("Add a provider registry that resolves a model id to its provider.")));
    seedDemoTodos(live);
    TranscriptModel *t = transcriptFor(live);
    TranscriptModel::Item th{QStringLiteral("thinking"),
                             QStringLiteral("Registry owns providers; lookup by exact model id.")};
    t->append(th);
    // Background tasks that ended: a long command cut to one line, and one that failed.
    addTaskNotice(live,
                  QStringLiteral("cd \"src/providers\" && cmake --build --preset dev --target "
                                 "skyrix_providers && ctest --preset dev -R provider_registry "
                                 "--output-on-failure\necho done"),
                  false);
    addTaskNotice(live, QStringLiteral("npm run lint -- --max-warnings 0"), true);
    TranscriptModel::Item a{
        QStringLiteral("assistant"),
        QStringLiteral("I'll add `ProviderRegistry` with `providerForModel()`, which returns the "
                       "first provider that lists the model:\n\n"
                       "```cpp\nIProvider *providerForModel(const QString &id) const;\n```\n\n"
                       "Then the agent loop asks it for")};
    a.streaming = true;
    t->append(a);
    Run run;
    run.model = QStringLiteral("claude-sonnet-5-5");
    run.provider = QStringLiteral("anthropic");
    run.status = tr("Writing");
    run.sawError = true; // no "ended unexpectedly" error when stopped
    m_runs.insert(live, run);
    // Thinking that streams for a few seconds and then goes quiet: the thinking row follows
    // its end, and the status line says how long the model has been silent.
    {
        const QString thinking = QStringLiteral("s-stripe");
        add(thinking, "user",
            textContent(QStringLiteral("Why do the webhook retries pile up after a deploy?")));
        TranscriptModel *tt = transcriptFor(thinking);
        TranscriptModel::Item thk{QStringLiteral("thinking"),
                                  QStringLiteral("The retries start right after the deploy, so "
                                                 "something in the rollout changes how fast "
                                                 "events are acknowledged.")};
        thk.streaming = true;
        const int row = tt->append(thk);
        Run run2;
        run2.model = QStringLiteral("claude-opus-5-5");
        run2.provider = QStringLiteral("anthropic");
        run2.status = tr("Thinking");
        run2.sawError = true;
        run2.heard.start();
        m_runs.insert(thinking, run2);
        auto *feed = new QTimer(this);
        feed->setInterval(250);
        connect(feed, &QTimer::timeout, this, [this, feed, thinking, row, n = 0]() mutable {
            auto it = m_runs.find(thinking);
            if (++n > 45 || it == m_runs.end()) {
                feed->deleteLater();
                return;
            }
            transcriptFor(thinking)->appendText(
                row, QStringLiteral("\n\nStep %1: the worker pool restarts, in-flight events "
                                    "time out and Stripe sends them again; each retry lands on "
                                    "a cold instance.")
                         .arg(n));
            it->heard.start();
            it->status = tr("Thinking · %1 tokens").arg(compactCount(120 + n * 48));
            if (thinking == m_currentSession)
                emit runningChanged();
        });
        feed->start();
    }
    m_queues[live] = {{newId(), QStringLiteral("Also add a unit test for an unknown model id.")},
                      {newId(), QStringLiteral("Then update the handoff doc.")}};
    // Background commands: one finished, one still running (ends with the app).
#ifdef Q_OS_WIN
    m_background.start(QStringLiteral("Write-Output 'built'"), QDir::tempPath(), live, nullptr);
    m_background.start(QStringLiteral("ping -n 600 127.0.0.1"), QDir::tempPath(), live, nullptr);
#else
    m_background.start(QStringLiteral("echo built"), QDir::tempPath(), live, nullptr);
    m_background.start(QStringLiteral("sleep 600"), QDir::tempPath(), live, nullptr);
#endif
    // And what Claude Code left running: a build writing to its output file, and a test
    // run that failed.
    {
        const QString log = QDir::temp().filePath(QStringLiteral("skyrix-demo-build.output"));
        QFile f(log);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            for (int i = 1; i <= 40; ++i)
                f.write(QStringLiteral(
                            "[%1/212] Building CXX object src/providers/Provider%1.cpp.obj\n")
                            .arg(i)
                            .toUtf8());
            f.write("\x1b[32mLinking CXX executable SkyrixCode.exe\x1b[0m\n");
        }
        CliTask build;
        build.taskId = QStringLiteral("demo-build");
        // As agents write them: into the project first, several lines, no description of
        // its own (the CLI repeats the command, cut).
        build.command = QStringLiteral(
            "cd \"C:/Users/dev/Projects/Skyrix Code\"; export PATH=\"/c/Qt/6.8.3/msvc/bin:$PATH\"\n"
            "cmd //c \"tools\\\\win-dev.cmd cmake --build --preset dev -j 4\" > build/dev.log "
            "2>&1\n"
            "tail -5 build/dev.log");
        build.description = build.command.left(120) + QStringLiteral("…");
        build.outputPath = log;
        build.startedAt = QDateTime::currentDateTime().addSecs(-83);
        CliTask tests;
        tests.taskId = QStringLiteral("demo-tests");
        tests.command = QStringLiteral("ctest --preset dev --output-on-failure");
        tests.description = QStringLiteral("Run the unit tests");
        tests.running = false;
        tests.failed = true;
        tests.summary =
            QStringLiteral("Background command \"Run the unit tests\" failed (exit code 8)");
        tests.startedAt = QDateTime::currentDateTime().addSecs(-400);
        tests.endedAt = tests.startedAt.addSecs(52);
        m_cliTasks[live] = {tests, build};
    }

    // Tool calls, one of them waiting for approval.
    const QString tools = QStringLiteral("s-pty");
    add(tools, "user", textContent(QStringLiteral("Build the terminal spike and run it.")));
    add(tools, "assistant",
        QJsonArray{QJsonObject{{"type", "text"},
                               {"text", QStringLiteral("Let me look at the PTY code first.")}},
                   QJsonObject{{"type", "tool_use"},
                               {"id", "d0"},
                               {"name", "shell"},
                               {"input", QJsonObject{{"command", "git status --short"}}}},
                   QJsonObject{{"type", "tool_use"},
                               {"id", "d1"},
                               {"name", "glob"},
                               {"input", QJsonObject{{"pattern", "src/platform/**/*.cpp"}}}},
                   QJsonObject{{"type", "tool_use"},
                               {"id", "d2"},
                               {"name", "read_file"},
                               {"input", QJsonObject{{"path", "src/platform/Pty.cpp"}}}},
                   QJsonObject{{"type", "tool_use"},
                               {"id", "d3"},
                               {"name", "edit_file"},
                               {"input", QJsonObject{{"path", "src/platform/Pty.cpp"},
                                                     {"old_string", "a"},
                                                     {"new_string", "b"}}}}},
        QStringLiteral("tool_use"));
    add(tools, "user",
        QJsonArray{QJsonObject{{"type", "tool_result"},
                               {"tool_use_id", "d0"},
                               {"content", " M src/platform/Pty.cpp"},
                               {"skyrix_meta", "exit 0"}},
                   QJsonObject{{"type", "tool_result"},
                               {"tool_use_id", "d1"},
                               {"content", "src/platform/Pty.cpp\nsrc/platform/SecretStore.cpp"},
                               {"skyrix_meta", "2 files"}},
                   QJsonObject{{"type", "tool_result"},
                               {"tool_use_id", "d2"},
                               {"content", "     1\t#include \"platform/Pty.h\""},
                               {"skyrix_meta", "184 lines"}},
                   QJsonObject{{"type", "tool_result"},
                               {"tool_use_id", "d3"},
                               {"content", "Edited src/platform/Pty.cpp."},
                               {"skyrix_meta", "+12 −3"}}});
    // Two subagents started in one response (they ran at the same time).
    add(tools, "assistant",
        QJsonArray{
            QJsonObject{{"type", "tool_use"},
                        {"id", "a1"},
                        {"name", "agent"},
                        {"input", QJsonObject{{"agent", "explore"},
                                              {"description", "Find every PTY resize caller"},
                                              {"prompt", "Find the callers of Pty::resize."}}}},
            QJsonObject{
                {"type", "tool_use"},
                {"id", "a2"},
                {"name", "agent"},
                {"input", QJsonObject{{"description", "Check the ConPTY docs"},
                                      {"prompt", "How does ResizePseudoConsole behave?"}}}}},
        QStringLiteral("tool_use"));
    add(tools, "user",
        QJsonArray{
            QJsonObject{{"type", "tool_result"},
                        {"tool_use_id", "a1"},
                        {"content", QStringLiteral("Two callers: TerminalView::geometryChange "
                                                   "(src/ui/TerminalView.cpp:212) and "
                                                   "TerminalPanel's font change "
                                                   "(src/ui/qml/panels/TerminalPanel.qml:88).")},
                        {"skyrix_meta", "6 tool calls · 14 s"}},
            QJsonObject{{"type", "tool_result"},
                        {"tool_use_id", "a2"},
                        {"content", QStringLiteral("ResizePseudoConsole is synchronous; output "
                                                   "written before it returns uses the old size.")},
                        {"skyrix_meta", "3 tool calls · 21 s"}},
            // A subagent in the background ended meanwhile: its report came with the results.
            QJsonObject{
                {"type", "text"},
                {"text",
                 QStringLiteral(
                     "Subagent a3 (reviewer, \"Review the resize patch\") finished:\n\n"
                     "## Review\n\n**Safe to merge** after one fix:\n\n"
                     "- `Pty::resize` runs before the first read: guard it with `m_started`.\n"
                     "- The test covers one size only; add a shrink case.")},
                {"skyrix_relay", "agent"}}});
    // Calls an official CLI ran itself (Claude Code), with thinking between them.
    auto cliCall = [](const char *name, const QJsonObject &input, const char *result,
                      bool error = false) {
        QJsonObject b{{"type", "skyrix_tool"},
                      {"name", QString::fromLatin1(name)},
                      {"input", input},
                      {"result", QString::fromLatin1(result)}};
        if (error)
            b.insert("is_error", true);
        return b;
    };
    QJsonObject editCall = cliCall("Edit",
                                   {{"file_path", "src/platform/Pty.cpp"},
                                    {"old_string", "a\n"},
                                    {"new_string", "b\nc\nd\ne\nf\n"}},
                                   "The file src/platform/Pty.cpp has been updated.");
    editCall.insert(
        "patch",
        QJsonArray{
            QJsonObject{{"oldStart", 41},
                        {"newStart", 41},
                        {"lines", QJsonArray{" void Pty::resize(int cols, int rows)", " {",
                                             "-    ResizePseudoConsole(m_console, {cols, rows});",
                                             "+    const PtySize size{cols, rows};",
                                             "+    if (!m_started || !size.valid())",
                                             "+        return; // the first read sets the size, "
                                             "otherwise the shell would draw its prompt twice",
                                             "+    ResizePseudoConsole(m_console, size);", " }"}}},
            QJsonObject{{"oldStart", 88},
                        {"newStart", 91},
                        {"lines", QJsonArray{" void Pty::start()", " {", "+    m_started = true;",
                                             "     readLoop();", " }"}}}});
    add(tools, "assistant",
        QJsonArray{
            QJsonObject{{"type", "thinking"},
                        {"thinking", QStringLiteral("Check how other projects size the PTY.")}},
            cliCall("ToolSearch", {{"query", "select:WebSearch,WebFetch"}}, "Loaded 2 tools."),
            cliCall("WebSearch", {{"query", "ConPTY resize pseudo console"}}, "8 results"),
            cliCall("Bash", {{"command", "ctest --preset dev -R pty"}},
                    "1 of 3 tests failed: test_pty::resize", true),
            cliCall("Write",
                    {{"file_path", "src/platform/PtySize.h"},
                     {"content", "#pragma once\n\nnamespace skyrix {\n\n// Columns and rows "
                                 "of a terminal.\nstruct PtySize {\n    int cols = 80;\n    "
                                 "int rows = 24;\n    bool valid() const { return cols > 0 && "
                                 "rows > 0; }\n};\n\n} // namespace skyrix\n"}},
                    "File created successfully at: src/platform/PtySize.h"),
            editCall,
            // Markup and line breaks in a command stay one plain line in its row.
            cliCall("Bash",
                    {{"command", "D=build/pty-demo; mkdir -p \"$D\"; echo \"<html>\n<p>test "
                                 "ok</p>\n</html>\" > \"$D/index.html\""}},
                    "<p>test ok</p>"),
            QJsonObject{
                {"type", "thinking"},
                {"thinking", QStringLiteral("Resize races the first read; file an issue.")}},
            cliCall("mcp__github__create_issue", {{"title", "PTY resize race"}}, "#214"),
            QJsonObject{{"type", "text"},
                        {"text", QStringLiteral("The resize test fails because the first read "
                                                "races the resize. I filed it and will fix the "
                                                "order next.")}}},
        QStringLiteral("end_turn"));
    // Load the transcript before the pending turn: its call is shown live below.
    transcriptFor(tools);
    add(tools, "assistant",
        QJsonArray{QJsonObject{{"type", "tool_use"},
                               {"id", "d4"},
                               {"name", "shell"},
                               {"input", QJsonObject{{"command", "cmake --build --preset dev"}}}}},
        QStringLiteral("tool_use"));
    {
        TranscriptModel *tt = transcriptFor(tools);
        TranscriptModel::Item row{QStringLiteral("tool")};
        row.title = QStringLiteral("cmake --build --preset dev");
        row.tool = QStringLiteral("shell");
        row.icon = QStringLiteral("terminal");
        row.streaming = true;
        Run pending;
        pending.model = QStringLiteral("claude-opus-5-5");
        pending.provider = QStringLiteral("anthropic");
        pending.status = tr("Waiting for your approval");
        pending.inTools = true;
        pending.awaitingModel = false;
        pending.awaitingApproval = true;
        pending.mode = QStringLiteral("ask");
        pending.ctx = {QStringLiteral("/demo/skyrix"), tools};
        pending.calls = {{QStringLiteral("d4"), QStringLiteral("shell"),
                          QJsonObject{{"command", "cmake --build --preset dev"}}, tt->append(row)}};
        pending.callIndex = 0;
        m_runs.insert(tools, pending);
    }

    // Plan mode: a plan waiting for the user's review.
    {
        const QString planning = QStringLiteral("s-blog");
        add(planning, "user",
            textContent(
                QStringLiteral("Plan the MDX pipeline for the blog before changing anything.")));
        transcriptFor(planning);
        const QJsonObject plan{
            {"title", QStringLiteral("MDX blog pipeline")},
            {"plan",
             QStringLiteral(
                 "**Goal:** posts in `content/blog/*.mdx`, built at deploy time.\n\n"
                 "1. Add `@next/mdx` and `remark-gfm`; wire them in `next.config.mjs`.\n"
                 "2. `lib/posts.ts`: read front matter (title, date, tags), sort by date.\n"
                 "3. `app/blog/[slug]/page.tsx`: render a post; `generateStaticParams` for all.\n"
                 "4. `app/blog/page.tsx`: the list, newest first.\n\n"
                 "**Verify:** `npm run build`, open two posts, check the RSS feed.\n\n"
                 "**Risk:** existing `/blog` links change slug format.")}};
        add(planning, "assistant",
            QJsonArray{QJsonObject{
                {"type", "tool_use"}, {"id", "p1"}, {"name", "submit_plan"}, {"input", plan}}},
            QStringLiteral("tool_use"));
        TranscriptModel *pt = transcriptFor(planning);
        TranscriptModel::Item row{QStringLiteral("tool")};
        row.title = QStringLiteral("MDX blog pipeline");
        row.tool = QStringLiteral("submit_plan");
        row.icon = QStringLiteral("plan");
        row.streaming = true;
        Run pending;
        pending.model = QStringLiteral("claude-haiku-5-5");
        pending.provider = QStringLiteral("anthropic");
        pending.status = tr("Waiting for your review of the plan");
        pending.inTools = true;
        pending.awaitingModel = false;
        pending.awaitingPlan = true;
        pending.mode = QStringLiteral("plan");
        pending.ctx = {QStringLiteral("/demo/web"), planning};
        pending.calls = {
            {QStringLiteral("p1"), QStringLiteral("submit_plan"), plan, pt->append(row)}};
        pending.callIndex = 0;
        m_runs.insert(planning, pending);
    }

    // A question from the agent waiting for an answer.
    {
        const QString asking = QStringLiteral("s-hero");
        // With a picture of the current hero (opens in the viewer, right-click copies it).
        const QString hero = demoRoot + QStringLiteral("/hero.png");
        {
            QImage img(1280, 720, QImage::Format_RGB32);
            QPainter p(&img);
            QLinearGradient g(0, 0, 1280, 720);
            g.setColorAt(0, QColor(0x1d, 0x4e, 0xd8));
            g.setColorAt(1, QColor(0x9d, 0x2b, 0xd9));
            p.fillRect(img.rect(), g);
            p.setPen(Qt::white);
            QFont f = p.font();
            f.setPixelSize(72);
            f.setBold(true);
            p.setFont(f);
            p.drawText(img.rect(), Qt::AlignCenter, QStringLiteral("Ship faster"));
            p.end();
            img.save(hero);
        }
        QJsonArray heroMsg = textContent(QStringLiteral("Redo the landing page hero."));
        heroMsg.append(QJsonObject{
            {"type", "image"},
            {"source", QJsonObject{{"type", "base64"}, {"media_type", "image/png"}, {"data", ""}}},
            {"skyrix_file", hero},
            {"skyrix_mention", hero + QStringLiteral("\t\timage\t\thero.png")}});
        add(asking, "user", heroMsg);
        transcriptFor(asking);
        const QJsonObject ask{
            {"question",
             QStringLiteral("The current hero has a video background. Keep it in the redesign?")},
            {"options",
             QJsonArray{
                 QJsonObject{
                     {"label", QStringLiteral("Replace with a static image")},
                     {"tag", QStringLiteral("Recommended")},
                     {"description", QStringLiteral("Faster first paint; the video is 4 MB.")}},
                 QJsonObject{{"label", QStringLiteral("Keep the video")},
                             {"description",
                              QStringLiteral("Lazy-load it after the page is interactive.")}},
                 QJsonObject{
                     {"label", QStringLiteral("Animated gradient")},
                     {"description", QStringLiteral("CSS only, matches the logo colours.")}}}}};
        add(asking, "assistant",
            QJsonArray{QJsonObject{
                {"type", "tool_use"}, {"id", "q1"}, {"name", "ask_user"}, {"input", ask}}},
            QStringLiteral("tool_use"));
        TranscriptModel::Item row{QStringLiteral("tool")};
        row.title = ask.value("question").toString();
        row.tool = QStringLiteral("ask_user");
        row.icon = QStringLiteral("message");
        row.streaming = true;
        Run pending;
        pending.model = QStringLiteral("claude-opus-5-5");
        pending.provider = QStringLiteral("anthropic");
        pending.status = tr("Waiting for your answer");
        pending.inTools = true;
        pending.awaitingModel = false;
        pending.awaitingAnswer = true;
        pending.mode = QStringLiteral("ask");
        pending.ctx = {QStringLiteral("/demo/web"), asking};
        pending.calls = {{QStringLiteral("q1"), QStringLiteral("ask_user"), ask,
                          transcriptFor(asking)->append(row)}};
        pending.callIndex = 0;
        m_runs.insert(asking, pending);
    }

    // Info panel: the demo projects have no folder, so their git state and memory are given.
    m_demoInfo = QVariantMap{
        {"path", QStringLiteral("C:\\Users\\dev\\Projects\\skyrix-code")},
        {"name", QStringLiteral("skyrix-code")},
        {"isRepo", true},
        {"branch", QStringLiteral("feat/conpty-resize")},
        {"upstream", QStringLiteral("origin/feat/conpty-resize")},
        {"ahead", 2},
        {"behind", 0},
        {"added", 148},
        {"removed", 37},
        {"files",
         QVariantList{
             QVariantMap{
                 {"path", "src/platform/Pty.cpp"}, {"status", "M"}, {"added", 42}, {"removed", 18}},
             QVariantMap{
                 {"path", "src/platform/Pty.h"}, {"status", "M"}, {"added", 6}, {"removed", 2}},
             QVariantMap{{"path", "src/ui/TerminalView.cpp"},
                         {"status", "M"},
                         {"added", 31},
                         {"removed", 17}},
             QVariantMap{{"path", "tests/test_pty_resize.cpp"},
                         {"status", "?"},
                         {"added", 69},
                         {"removed", 0}},
             QVariantMap{
                 {"path", "docs/old-notes.md"}, {"status", "D"}, {"added", 0}, {"removed", 0}}}},
        {"memory",
         QVariantList{
             QVariantMap{{"name", "AGENTS.md"}, {"path", ""}, {"bytes", 6144}, {"cut", false}},
             QVariantMap{{"name", "CLAUDE.md"}, {"path", ""}, {"bytes", 2210}, {"cut", false}}}}};
    {
        auto demoAgent = [this](const char *id, const char *handle, const char *def,
                                const char *title, const char *state, const char *step,
                                const char *report, const char *meta) {
            AgentRun a;
            a.parentId = QStringLiteral("s-pty");
            a.handle = QString::fromLatin1(handle);
            a.def = QString::fromLatin1(def);
            a.title = QString::fromLatin1(title);
            a.state = QString::fromLatin1(state);
            a.lastStep = QString::fromLatin1(step);
            a.report = QString::fromUtf8(report);
            a.meta = QString::fromUtf8(meta);
            m_agentRuns.insert(QString::fromLatin1(id), a);
        };
        demoAgent("demo-a1", "a1", "explore", "Find every PTY resize caller", "done", "",
                  "## Callers\n\n**Two** places resize the PTY:\n\n"
                  "- `TerminalView::geometryChange` (src/ui/TerminalView.cpp:212)\n"
                  "- TerminalPanel's font change (src/ui/qml/panels/TerminalPanel.qml:88)",
                  "6 tool calls · 14 s");
        demoAgent("demo-a2", "a2", "general-purpose", "Write the resize regression test", "running",
                  "Edited tests/test_pty_resize.cpp", "", "");
        demoAgent("demo-a3", "a3", "code-reviewer", "Review the PTY diff", "paused",
                  "Read src/platform/Pty.cpp", "", "");
        // Their conversations, to watch: a1 has ended, a2 is at work.
        auto agentSession = [this](const char *id, const char *title, int agoSecs) {
            SessionRecord a;
            a.id = QString::fromLatin1(id);
            a.projectId = QStringLiteral("skyrix");
            a.parentId = QStringLiteral("s-pty");
            a.kind = QStringLiteral("agent");
            a.title = QString::fromLatin1(title);
            a.model = QStringLiteral("claude-sonnet-5-5");
            a.createdAt = QDateTime::currentDateTime().addSecs(-agoSecs);
            a.updatedAt = a.createdAt;
            m_store.addSession(a);
        };
        agentSession("demo-a1", "Find every PTY resize caller", 300);
        add("demo-a1", "user", textContent(QStringLiteral("Find the callers of Pty::resize.")));
        add("demo-a1", "assistant",
            QJsonArray{QJsonObject{{"type", "tool_use"},
                                   {"id", "g1"},
                                   {"name", "grep"},
                                   {"input", QJsonObject{{"pattern", "resize\\("}}}}},
            QStringLiteral("tool_use"));
        add("demo-a1", "user",
            QJsonArray{QJsonObject{{"type", "tool_result"},
                                   {"tool_use_id", "g1"},
                                   {"content", QStringLiteral("src/ui/TerminalView.cpp:212\n"
                                                              "src/ui/qml/panels/"
                                                              "TerminalPanel.qml:88")},
                                   {"skyrix_meta", "2 matches"}}});
        add("demo-a1", "assistant",
            textContent(QStringLiteral(
                "## Callers\n\n**Two** places resize the PTY:\n\n"
                "- `TerminalView::geometryChange` (src/ui/TerminalView.cpp:212)\n"
                "- TerminalPanel's font change (src/ui/qml/panels/TerminalPanel.qml:88)")),
            QStringLiteral("end_turn"));
        agentSession("demo-a2", "Write the resize regression test", 120);
        add("demo-a2", "user",
            textContent(QStringLiteral("Write a regression test for the PTY resize race.")));
        add("demo-a2", "assistant",
            QJsonArray{QJsonObject{{"type", "text"},
                                   {"text", QStringLiteral("I'll mirror the existing PTY tests.")}},
                       QJsonObject{{"type", "tool_use"},
                                   {"id", "w1"},
                                   {"name", "write_file"},
                                   {"input", QJsonObject{{"path", "tests/test_pty_resize.cpp"},
                                                         {"content", "// test"}}}}},
            QStringLiteral("tool_use"));
        add("demo-a2", "user",
            QJsonArray{QJsonObject{{"type", "tool_result"},
                                   {"tool_use_id", "w1"},
                                   {"content", QStringLiteral("Wrote tests/test_pty_resize.cpp.")},
                                   {"skyrix_meta", "+69 −0"}}});
        TranscriptModel *working = transcriptFor(QStringLiteral("demo-a2"));
        TranscriptModel::Item step{QStringLiteral("tool")};
        step.tool = QStringLiteral("shell");
        step.icon = QStringLiteral("terminal");
        step.title = QStringLiteral("ctest --preset dev -R pty_resize");
        step.streaming = true;
        working->append(step);
        Run agentRun;
        agentRun.provider = QStringLiteral("anthropic");
        agentRun.status = tr("Running ctest --preset dev -R pty_resize");
        agentRun.sawError = true;
        m_runs.insert(QStringLiteral("demo-a2"), agentRun);
        if (TranscriptModel *parent = m_transcripts.value(QStringLiteral("s-pty")))
            linkAgentRows(QStringLiteral("s-pty"), parent);
    }
    m_currentProject = QStringLiteral("skyrix");
    rebuildProjects();
    emit currentChanged();
}

} // namespace skyrix
