#pragma once

#include <functional>

#include "tools/Tool.h"

namespace skyrix {

// The agent's to-do list: plan the steps of a task, check them off, rewrite or drop them.
// The list belongs to the session; the owner (SessionManager) keeps it and applies the call.
class TodoTool : public ITool {
public:
    using Handler = std::function<ToolResult(const ToolContext &, const QJsonObject &)>;
    explicit TodoTool(Handler handler) : m_handler(std::move(handler)) {}

    QString name() const override { return QStringLiteral("todo"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; } // changes no files: fine in Plan
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("check"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

private:
    Handler m_handler;
};

} // namespace skyrix
