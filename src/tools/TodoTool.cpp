#include "tools/TodoTool.h"

#include <QJsonArray>

namespace skyrix {

QString TodoTool::description() const
{
    return QStringLiteral(
        "Your to-do list for this session, shown to the user next to the chat. Use it whenever "
        "you start work (changing code, investigating, running builds), not only for long tasks: "
        "plan the steps first (action \"set\"), mark the step "
        "you start as in_progress and check it off (status \"completed\") as soon as it is "
        "done, one step in progress at a time. Add steps you discover (\"add\"), rewrite a "
        "step's text (\"update\" with text), reopen one (status \"pending\") or drop one that "
        "no longer applies (\"remove\"). Steps keep their id. Every call answers with the "
        "whole list. Skip it only for a plain answer or a one-line change.");
}

QJsonObject TodoTool::inputSchema() const
{
    // Flat on purpose: some providers reject oneOf/anyOf in tool schemas.
    const QJsonObject status{
        {"type", "string"},
        {"enum", QJsonArray{"pending", "in_progress", "completed"}},
        {"description", "pending (not started), in_progress (working on it now), completed"}};
    return QJsonObject{
        {"type", "object"},
        {"properties",
         QJsonObject{
             {"action", QJsonObject{{"type", "string"},
                                    {"enum", QJsonArray{"set", "add", "update", "remove"}},
                                    {"description",
                                     "set: replace the whole list with `items`. add: "
                                     "append `text` (or `items`). update: change `text` "
                                     "and/or `status` of step `id`. remove: drop step `id`."}}},
             {"items",
              QJsonObject{
                  {"type", "array"},
                  {"description", "Steps for set/add, in order."},
                  {"items",
                   QJsonObject{{"type", "object"},
                               {"properties", QJsonObject{{"text", QJsonObject{{"type", "string"}}},
                                                          {"status", status}}},
                               {"required", QJsonArray{"text"}}}}}},
             {"id",
              QJsonObject{{"type", "integer"}, {"description", "Step id for update/remove."}}},
             {"text",
              QJsonObject{{"type", "string"}, {"description", "Step text for add/update."}}},
             {"status", status}}},
        {"required", QJsonArray{"action"}}};
}

QString TodoTool::title(const QJsonObject &input) const
{
    const QString action = input.value(QStringLiteral("action")).toString();
    const QString id = QString::number(input.value(QStringLiteral("id")).toInt());
    if (action == QLatin1String("set")) {
        const int n = int(input.value(QStringLiteral("items")).toArray().size());
        return QObject::tr("Planned %n steps", "", n);
    }
    if (action == QLatin1String("add"))
        return QObject::tr("Added a step: %1")
            .arg(input.value(QStringLiteral("text")).toString().simplified().left(80));
    if (action == QLatin1String("remove"))
        return QObject::tr("Removed step %1").arg(id);
    if (action == QLatin1String("update")) {
        const QString s = input.value(QStringLiteral("status")).toString();
        if (s == QLatin1String("completed"))
            return QObject::tr("Checked off step %1").arg(id);
        if (s == QLatin1String("in_progress"))
            return QObject::tr("Started step %1").arg(id);
        if (s == QLatin1String("pending"))
            return QObject::tr("Reopened step %1").arg(id);
        return QObject::tr("Rewrote step %1").arg(id);
    }
    return QObject::tr("To-do list");
}

ToolJob *TodoTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    ToolResult r = m_handler ? m_handler(ctx, input)
                             : ToolResult{QStringLiteral("The to-do list is not available."), true,
                                          QObject::tr("error")};
    return new ImmediateJob(std::move(r), parent);
}

} // namespace skyrix
