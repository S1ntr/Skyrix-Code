// SessionManager: the agent names its session. On a session's first turn the agent (native,
// or an official CLI over the MCP bridge as mcp__skyrix__session_title) calls session_title
// before it answers; until then the session carries the start of the user's first message.

#include "app/SessionManager.h"

#include <QJsonArray>
#include <QJsonObject>

#include "tools/ToolRegistry.h"

namespace skyrix {

namespace {

const char *kSessionTitle = "session_title";

class SessionTitleTool : public ITool {
public:
    using Apply = std::function<ToolResult(const ToolContext &, const QString &)>;
    explicit SessionTitleTool(Apply apply) : m_apply(std::move(apply)) {}

    QString name() const override { return QLatin1String(kSessionTitle); }
    QString description() const override
    {
        return QStringLiteral(
            "Names this session in the user's session list. Give a short title (2 to 6 words, "
            "in the language the user writes in, no quotes or trailing period) that says what "
            "the conversation is about, e.g. \"Fix login redirect loop\".");
    }
    QJsonObject inputSchema() const override
    {
        return {{"type", "object"},
                {"properties",
                 QJsonObject{{"title", QJsonObject{{"type", "string"},
                                                   {"description", "The session's title"}}}}},
                {"required", QJsonArray{"title"}}};
    }
    ToolKind kind() const override { return ToolKind::Read; } // nothing to approve
    QString title(const QJsonObject &input) const override
    {
        return SessionManager::cleanTitle(input.value("title").toString());
    }
    QString icon() const override { return QStringLiteral("pencil"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override
    {
        return new ImmediateJob(m_apply(ctx, input.value("title").toString()), parent);
    }

private:
    Apply m_apply;
};

} // namespace

bool SessionManager::isTitleTool(const QString &name)
{
    return name == QLatin1String(kSessionTitle);
}

QString SessionManager::cleanTitle(const QString &raw)
{
    QString t = raw.simplified();
    // Quotes around it and a full stop at the end are not part of a name.
    static const QString quotes = QStringLiteral("\"'`“”„‘’«»");
    while (t.size() > 1 && quotes.contains(t.front()) && quotes.contains(t.back()))
        t = t.mid(1, t.size() - 2).trimmed();
    while (t.endsWith(QLatin1Char('.')) && !t.endsWith(QLatin1String("..")))
        t.chop(1);
    return titleFrom(t);
}

void SessionManager::installTitleTool()
{
    m_tools->add(
        std::make_unique<SessionTitleTool>([this](const ToolContext &ctx, const QString &raw) {
            const QString t = cleanTitle(raw);
            if (t.isEmpty())
                return ToolResult{tr("The title is empty."), true, tr("error")};
            m_titled.insert(ctx.sessionId);
            renameSession(ctx.sessionId, t);
            return ToolResult{tr("The session is named \"%1\". Now go on with the user's request; "
                                 "do not mention the title.")
                                  .arg(t),
                              false,
                              {}};
        }));
}

bool SessionManager::needsTitle(const QString &sessionId) const
{
    const auto s = m_store.session(sessionId);
    if (!s || !s->parentId.isEmpty()) // side chats and subagents have their own names
        return false;
    // The first turn only: one message the user wrote (tool results are user messages too).
    int asked = 0;
    for (const MessageRecord &m : m_store.messages(sessionId)) {
        if (m.role != QLatin1String("user"))
            continue;
        for (const QJsonValue &b : m.content)
            if (b.toObject().value("type").toString() != QLatin1String("tool_result")) {
                ++asked;
                break;
            }
    }
    return asked == 1;
}

QString SessionManager::titlePrompt(const QString &sessionId, const QString &toolName) const
{
    // Offered all through the first turn (the history keeps the call), asked for until done.
    if (m_titled.contains(sessionId))
        return {};
    return QStringLiteral(
               "This is the session's first turn: before anything else (before other tools and "
               "before you answer), call %1 once with a short title for the session. Do not "
               "mention it in your answer.")
        .arg(toolName);
}

} // namespace skyrix
