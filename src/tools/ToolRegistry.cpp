#include "tools/ToolRegistry.h"

#include "tools/AskUserTool.h"
#include "tools/FileTools.h"
#include "tools/ShellTool.h"
#include "tools/WebTools.h"

namespace skyrix {

void ToolRegistry::add(std::unique_ptr<ITool> tool)
{
    if (!tool || find(tool->name()))
        return;
    m_tools.push_back(std::move(tool));
}

ITool *ToolRegistry::find(const QString &name) const
{
    for (const auto &t : m_tools)
        if (t->name() == name)
            return t.get();
    return nullptr;
}

QList<ITool *> ToolRegistry::all() const
{
    QList<ITool *> out;
    for (const auto &t : m_tools)
        out.append(t.get());
    return out;
}

QList<ToolSpec> ToolRegistry::specs(bool readOnly) const
{
    QList<ToolSpec> out;
    for (const auto &t : m_tools)
        if (t->available() &&
            (!readOnly || t->kind() == ToolKind::Read || t->kind() == ToolKind::Network))
            out.append(t->spec());
    return out;
}

std::unique_ptr<ToolRegistry> ToolRegistry::createDefault(IBackgroundProcesses *background)
{
    auto r = std::make_unique<ToolRegistry>();
    r->add(std::make_unique<ReadFileTool>());
    r->add(std::make_unique<ListDirTool>());
    r->add(std::make_unique<GlobTool>());
    r->add(std::make_unique<GrepTool>());
    r->add(std::make_unique<EditFileTool>());
    r->add(std::make_unique<MultiEditTool>());
    r->add(std::make_unique<NotebookEditTool>());
    r->add(std::make_unique<WriteFileTool>());
    r->add(std::make_unique<ShellTool>(background));
    if (background) {
        r->add(std::make_unique<ShellOutputTool>(background));
        r->add(std::make_unique<ShellKillTool>(background));
    }
    r->add(std::make_unique<WebSearchTool>());
    r->add(std::make_unique<WebFetchTool>());
    r->add(std::make_unique<AskUserTool>());
    return r;
}

} // namespace skyrix
