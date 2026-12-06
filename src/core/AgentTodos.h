#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVariantList>

namespace skyrix {

// One step of the agent's to-do list.
struct TodoItem {
    int id = 0; // stable: assigned when added, never renumbered (only `set` restarts)
    QString text;
    QString status;     // pending | in_progress | completed
    QString activeText; // "Running the tests" while in progress (Claude Code's activeForm)
};

// The agent's own to-do list for a session. Changed by the native `todo` tool and by
// Claude Code's TodoWrite; rebuilt from the stored conversation, so it survives a
// restart and follows a rewind.
class TodoList {
public:
    // The native `todo` tool: action set | add | update | remove. Returns an error for the
    // model and leaves the list unchanged, or empty when the list changed.
    QString apply(const QJsonObject &input);
    // Claude Code's TodoWrite: the whole list each time ({todos: [{content, status, activeForm}]}).
    void applyTodoWrite(const QJsonObject &input);

    // Replays the stored messages (content arrays, oldest first): native `todo` calls whose
    // stored result is not an error (a call still running has no result yet and is not
    // counted), and every TodoWrite Claude Code ran.
    static TodoList replay(const QList<QJsonArray> &messages);

    // The list as the tool answers it to the model, with what to do next while steps are open.
    QString summary() const;
    // For the agent's prompt while steps are open (empty otherwise): the list as it stands and
    // that it has to be kept current.
    QString openReminder() const;
    // [{ id, text, status, activeText }] for QML.
    QVariantList toVariant() const;

    const QList<TodoItem> &items() const { return m_items; }
    bool isEmpty() const { return m_items.isEmpty(); }

    static QString normalizedStatus(const QString &status); // empty when unknown

private:
    QList<TodoItem> m_items;
    int m_nextId = 1;
};

} // namespace skyrix
