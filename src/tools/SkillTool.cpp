#include "tools/SkillTool.h"

#include <QJsonArray>

namespace skyrix {

QString SkillTool::description() const
{
    return QStringLiteral(
        "Load an Agent Skill listed in the system prompt under \"Skills\". Returns the "
        "skill's SKILL.md instructions, its folder and its files. Pass `file` (a path "
        "relative to the skill's folder) to read one of those files when the instructions "
        "refer to it. Load a skill before doing the work it covers.");
}

QJsonObject SkillTool::inputSchema() const
{
    return QJsonObject{
        {"type", "object"},
        {"properties",
         QJsonObject{
             {"name", QJsonObject{{"type", "string"}, {"description", "The skill's name."}}},
             {"file", QJsonObject{{"type", "string"},
                                  {"description", "Optional: a file of the skill, relative to "
                                                  "its folder (e.g. references/api.md)."}}}}},
        {"required", QJsonArray{"name"}}};
}

QString SkillTool::title(const QJsonObject &input) const
{
    const QString name = input.value("name").toString();
    const QString file = input.value("file").toString();
    return file.isEmpty() ? QObject::tr("Loaded skill %1").arg(name)
                          : QObject::tr("Read %1 from skill %2").arg(file, name);
}

ToolResult SkillTool::run(const QJsonObject &input, const ToolContext &ctx) const
{
    const SkillCatalog *catalog = m_catalog ? m_catalog() : nullptr;
    if (!catalog)
        return {QObject::tr("Skills are not available."), true, QObject::tr("error")};
    QString error;
    const QString text = catalog->load(input.value("name").toString(),
                                       input.value("file").toString(), ctx.projectRoot, &error);
    if (!error.isEmpty())
        return {error, true, QObject::tr("error")};
    const int lines = int(text.count(QLatin1Char('\n'))) + 1;
    return {text, false, countText(lines, QObject::tr("1 line"), QObject::tr("%1 lines"))};
}

ToolJob *SkillTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    return new ImmediateJob(run(input, ctx), parent);
}

} // namespace skyrix
