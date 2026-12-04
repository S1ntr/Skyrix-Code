#pragma once

#include <functional>

#include "core/Skills.h"
#include "tools/Tool.h"

namespace skyrix {

// Loads an Agent Skill: SKILL.md with the skill's folder and file list, or one file of
// the skill. Read-only, no approval; the transcript row reads "Loaded skill <name>".
class SkillTool : public ITool {
public:
    // The catalog may change (installs, the user's switches): asked on every call.
    explicit SkillTool(std::function<const SkillCatalog *()> catalog)
        : m_catalog(std::move(catalog))
    {
    }

    QString name() const override { return QStringLiteral("skill"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("sparkle"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    ToolResult run(const QJsonObject &input, const ToolContext &ctx) const;

private:
    std::function<const SkillCatalog *()> m_catalog;
};

} // namespace skyrix
