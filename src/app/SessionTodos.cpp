// SessionManager: the agent's to-do list per session (native `todo` tool and Claude
// Code's TodoWrite), kept apart from the agent loop in SessionManager.cpp.

#include "app/SessionManager.h"
#include "tools/TodoTool.h"

namespace skyrix {

TodoList &SessionManager::todoList(const QString &sessionId) const
{
    auto it = m_todos.find(sessionId);
    if (it == m_todos.end()) {
        QList<QJsonArray> contents;
        for (const MessageRecord &m : m_store.messages(sessionId))
            contents.append(m.content);
        it = m_todos.insert(sessionId, TodoList::replay(contents));
    }
    return *it;
}

QVariantList SessionManager::todos() const
{
    return m_currentSession.isEmpty() ? QVariantList() : todoList(m_currentSession).toVariant();
}

void SessionManager::installTodoTool()
{
    m_tools->add(
        std::make_unique<TodoTool>([this](const ToolContext &ctx, const QJsonObject &input) {
            TodoList &list = todoList(ctx.sessionId);
            const QString error = list.apply(input);
            if (!error.isEmpty())
                return ToolResult{error + QLatin1Char('\n') + list.summary(), true, tr("error")};
            if (ctx.sessionId == m_currentSession)
                emit todosChanged();
            int done = 0;
            for (const TodoItem &t : list.items())
                done += t.status == QLatin1String("completed");
            return ToolResult{list.summary(), false,
                              tr("%1 of %2 done").arg(done).arg(list.items().size())};
        }));
}

void SessionManager::applyCliTodos(const QString &sessionId, const QJsonObject &input)
{
    todoList(sessionId).applyTodoWrite(input);
    if (sessionId == m_currentSession)
        emit todosChanged();
}

// --demo-usage: a plan with steps done, one in progress (a long one that wraps); longer
// than the list shows, so it scrolls to the step in progress.
void SessionManager::seedDemoTodos(const QString &sessionId)
{
    const auto step = [](const char *text, const char *status) {
        return QJsonObject{{"text", QLatin1String(text)}, {"status", QLatin1String(status)}};
    };
    const QJsonObject plan{
        {"action", "set"},
        {"items",
         QJsonArray{step("Read how the agent loop picks a provider", "completed"),
                    step("List the providers and the models each one serves", "completed"),
                    step("Sketch the registry interface", "completed"),
                    step("Add ProviderRegistry with providerForModel()", "completed"),
                    step("Register Anthropic, OpenAI and Google at startup", "completed"),
                    step("Move the model list to the registry", "completed"),
                    step("Drop the old provider switch", "completed"),
                    step("Route the agent loop and the model picker through the registry so "
                         "that every model id resolves to exactly one provider",
                         "in_progress"),
                    step("Unit test: unknown model id", "pending"),
                    step("Update the handoff doc", "pending")}}};
    MessageRecord call;
    call.sessionId = sessionId;
    call.role = QStringLiteral("assistant");
    call.provider = QStringLiteral("anthropic");
    call.stopReason = QStringLiteral("tool_use");
    call.content = QJsonArray{
        QJsonObject{{"type", "tool_use"}, {"id", "todo1"}, {"name", "todo"}, {"input", plan}}};
    m_store.appendMessage(call);
    MessageRecord answer;
    answer.sessionId = sessionId;
    answer.role = QStringLiteral("user");
    answer.provider = call.provider;
    answer.content = QJsonArray{QJsonObject{{"type", "tool_result"},
                                            {"tool_use_id", "todo1"},
                                            {"content", "ok"},
                                            {"skyrix_meta", tr("1 of 5 done")}}};
    m_store.appendMessage(answer);
    m_todos.remove(sessionId);
}

void SessionManager::forgetTodos(const QString &sessionId)
{
    m_todos.remove(sessionId);
    if (sessionId == m_currentSession)
        emit todosChanged();
}

} // namespace skyrix
