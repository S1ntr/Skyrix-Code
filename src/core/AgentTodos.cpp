#include "core/AgentTodos.h"

#include <QSet>
#include <QVariantMap>
#include <algorithm>

namespace skyrix {

namespace {

int idOf(const QJsonValue &v)
{
    if (v.isDouble())
        return v.toInt();
    bool ok = false;
    const int id = v.toString().trimmed().toInt(&ok);
    return ok ? id : 0;
}

QString textOf(const QJsonValue &v)
{
    if (v.isString())
        return v.toString().simplified();
    const QJsonObject o = v.toObject();
    for (const char *key : {"text", "content", "title"}) {
        const QString t = o.value(QLatin1String(key)).toString().simplified();
        if (!t.isEmpty())
            return t;
    }
    return {};
}

} // namespace

QString TodoList::normalizedStatus(const QString &status)
{
    const QString s = status.trimmed().toLower();
    if (s.isEmpty() || s == QLatin1String("pending") || s == QLatin1String("todo") ||
        s == QLatin1String("open"))
        return QStringLiteral("pending");
    if (s == QLatin1String("in_progress") || s == QLatin1String("in-progress") ||
        s == QLatin1String("active") || s == QLatin1String("doing"))
        return QStringLiteral("in_progress");
    if (s == QLatin1String("completed") || s == QLatin1String("done") ||
        s == QLatin1String("complete"))
        return QStringLiteral("completed");
    return {};
}

QString TodoList::apply(const QJsonObject &input)
{
    const QString action = input.value(QStringLiteral("action")).toString().trimmed().toLower();
    QList<TodoItem> items = m_items;
    int nextId = m_nextId;

    // New steps from `items` (strings or {text, status}) or a single `text`.
    const auto newSteps = [&input](QList<TodoItem> *out, QString *error) {
        QJsonArray list = input.value(QStringLiteral("items")).toArray();
        if (list.isEmpty() && input.contains(QStringLiteral("text")))
            list.append(QJsonObject{{"text", input.value(QStringLiteral("text"))},
                                    {"status", input.value(QStringLiteral("status"))}});
        for (const auto &v : std::as_const(list)) {
            TodoItem item;
            item.text = textOf(v);
            item.status = normalizedStatus(v.toObject().value(QStringLiteral("status")).toString());
            if (item.text.isEmpty()) {
                *error = QStringLiteral("Every step needs a text.");
                return;
            }
            if (item.status.isEmpty()) {
                *error = QStringLiteral("Unknown status. Use pending, in_progress or completed.");
                return;
            }
            out->append(item);
        }
    };
    const auto find = [&items](int id) {
        for (int i = 0; i < items.size(); ++i)
            if (items[i].id == id)
                return i;
        return -1;
    };
    const auto noStep = [&items](int id) {
        QStringList ids;
        for (const TodoItem &t : std::as_const(items))
            ids << QString::number(t.id);
        return ids.isEmpty() ? QStringLiteral("No step %1: the list is empty.").arg(id)
                             : QStringLiteral("No step %1. The steps are %2.")
                                   .arg(id)
                                   .arg(ids.join(QStringLiteral(", ")));
    };

    QString error;
    if (action == QLatin1String("set")) {
        QList<TodoItem> steps;
        newSteps(&steps, &error);
        if (!error.isEmpty())
            return error;
        items.clear();
        nextId = 1;
        for (TodoItem &t : steps) {
            t.id = nextId++;
            items.append(t);
        }
    } else if (action == QLatin1String("add")) {
        QList<TodoItem> steps;
        newSteps(&steps, &error);
        if (!error.isEmpty())
            return error;
        if (steps.isEmpty())
            return QStringLiteral("Give the step in `text` (or several in `items`).");
        for (TodoItem &t : steps) {
            t.id = nextId++;
            items.append(t);
        }
    } else if (action == QLatin1String("update")) {
        const int id = idOf(input.value(QStringLiteral("id")));
        const int at = find(id);
        if (at < 0)
            return noStep(id);
        const QString text = input.value(QStringLiteral("text")).toString().simplified();
        const bool hasStatus = input.contains(QStringLiteral("status")) &&
                               !input.value(QStringLiteral("status")).toString().isEmpty();
        const QString status = normalizedStatus(input.value(QStringLiteral("status")).toString());
        if (text.isEmpty() && !hasStatus)
            return QStringLiteral("Give a new `text`, a `status`, or both.");
        if (hasStatus && status.isEmpty())
            return QStringLiteral("Unknown status. Use pending, in_progress or completed.");
        if (!text.isEmpty())
            items[at].text = text;
        if (hasStatus)
            items[at].status = status;
    } else if (action == QLatin1String("remove")) {
        const int id = idOf(input.value(QStringLiteral("id")));
        const int at = find(id);
        if (at < 0)
            return noStep(id);
        items.removeAt(at);
    } else {
        return QStringLiteral("Unknown action. Use set, add, update or remove.");
    }
    m_items = std::move(items);
    m_nextId = nextId;
    return {};
}

void TodoList::applyTodoWrite(const QJsonObject &input)
{
    // Shape seen in Claude Code: {todos: [{content, status, activeForm}]}. Unknown fields
    // are ignored; a step without text is skipped rather than failing the whole list.
    QList<TodoItem> items;
    int nextId = 1;
    for (const auto &v : input.value(QStringLiteral("todos")).toArray()) {
        const QJsonObject o = v.toObject();
        TodoItem t;
        t.text = textOf(v);
        if (t.text.isEmpty())
            continue;
        t.status = normalizedStatus(o.value(QStringLiteral("status")).toString());
        if (t.status.isEmpty())
            t.status = QStringLiteral("pending");
        t.activeText = o.value(QStringLiteral("activeForm")).toString().simplified();
        t.id = nextId++;
        items.append(t);
    }
    m_items = std::move(items);
    m_nextId = nextId;
}

TodoList TodoList::replay(const QList<QJsonArray> &messages)
{
    QSet<QString> answered; // native calls with a stored, successful result
    for (const QJsonArray &content : messages)
        for (const auto &v : content) {
            const QJsonObject b = v.toObject();
            if (b.value(QStringLiteral("type")).toString() == QLatin1String("tool_result") &&
                !b.value(QStringLiteral("is_error")).toBool())
                answered.insert(b.value(QStringLiteral("tool_use_id")).toString());
        }
    TodoList list;
    for (const QJsonArray &content : messages)
        for (const auto &v : content) {
            const QJsonObject b = v.toObject();
            const QString type = b.value(QStringLiteral("type")).toString();
            const QString name = b.value(QStringLiteral("name")).toString();
            const QJsonObject input = b.value(QStringLiteral("input")).toObject();
            if (type == QLatin1String("tool_use") && name == QLatin1String("todo") &&
                answered.contains(b.value(QStringLiteral("id")).toString()))
                list.apply(input);
            else if (type == QLatin1String("skyrix_tool") &&
                     !b.value(QStringLiteral("is_error")).toBool()) {
                if (name == QLatin1String("TodoWrite"))
                    list.applyTodoWrite(input);
                else if (name == QLatin1String("mcp__skyrix__todo")) // a CLI over the bridge
                    list.apply(input);
            }
        }
    return list;
}

QString TodoList::summary() const
{
    if (m_items.isEmpty())
        return QStringLiteral("The to-do list is empty.");
    int done = 0;
    QStringList lines;
    for (const TodoItem &t : m_items) {
        done += t.status == QLatin1String("completed");
        const char *mark = t.status == QLatin1String("completed")     ? "[x]"
                           : t.status == QLatin1String("in_progress") ? "[>]"
                                                                      : "[ ]";
        lines << QStringLiteral("%1 %2. %3").arg(QLatin1String(mark)).arg(t.id).arg(t.text);
    }
    QString out = QStringLiteral("To-do list, %1 of %2 done:\n%3")
                      .arg(done)
                      .arg(m_items.size())
                      .arg(lines.join(QLatin1Char('\n')));
    if (done < m_items.size()) {
        const bool running = std::any_of(m_items.cbegin(), m_items.cend(), [](const TodoItem &t) {
            return t.status == QLatin1String("in_progress");
        });
        out += running ? QStringLiteral("\nWhen the step in progress is done, check it off and "
                                        "mark the next one in progress right away.")
                       : QStringLiteral("\nMark the step you start now as in_progress.");
    }
    return out;
}

QString TodoList::openReminder() const
{
    const bool open = std::any_of(m_items.cbegin(), m_items.cend(), [](const TodoItem &t) {
        return t.status != QLatin1String("completed");
    });
    if (!open)
        return {};
    return QStringLiteral("Your to-do list from earlier still has open steps (the user sees it "
                          "beside the chat):\n%1\nBring it up to date first: check off what is "
                          "already done, mark what you work on now as in progress, and remove "
                          "steps that no longer apply.")
        .arg(summary());
}

QVariantList TodoList::toVariant() const
{
    QVariantList out;
    for (const TodoItem &t : m_items)
        out.append(QVariantMap{
            {"id", t.id}, {"text", t.text}, {"status", t.status}, {"activeText", t.activeText}});
    return out;
}

} // namespace skyrix
