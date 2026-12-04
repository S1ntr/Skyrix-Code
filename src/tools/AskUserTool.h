#pragma once

#include "tools/Tool.h"

namespace skyrix {

// Lets the agent ask the user a multiple-choice question. The agent loop answers
// it from the UI (SessionManager::answerQuestion); start() is never used.
class AskUserTool : public ITool {
public:
    QString name() const override { return QStringLiteral("ask_user"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("message"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    struct Option {
        QString key; // "A", "B", …
        QString label;
        QString description;
        QString tag; // e.g. "Recommended", chosen by the agent
    };
    // Valid options (2–4, non-empty labels) in order; empty when the input is unusable.
    static QList<Option> options(const QJsonObject &input);
    static bool allowsCustom(const QJsonObject &input);
};

} // namespace skyrix
