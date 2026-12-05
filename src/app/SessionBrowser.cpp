// SessionManager: the agent's browser tools and the bridge the browser panel answers.

#include "app/SessionManager.h"
#include "tools/BrowserTools.h"

namespace skyrix {

void SessionManager::installBrowserTools()
{
    m_browser = new BrowserBridge(this);
    for (auto &tool : BrowserTool::all([this]() -> IBrowser * { return m_browser; }))
        m_tools->add(std::move(tool));
}

} // namespace skyrix
