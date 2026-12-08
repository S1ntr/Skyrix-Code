// SessionManager: the agent's browser tools and the bridge the browser panel answers.

#include "app/SessionManager.h"
#include "tools/BrowserTools.h"

namespace skyrix {

void SessionManager::installBrowserTools()
{
    m_browser = new BrowserBridge(this);
    // Every session has a browser of its own; a subagent and a side chat work in the one of
    // the session they belong to, where the user watches them.
    m_browser->setSessionResolver([this](const QString &id) {
        QString s = id;
        for (int depth = 0; depth < 8 && !s.isEmpty(); ++depth) {
            const auto r = m_store.session(s);
            if (!r || r->parentId.isEmpty())
                break;
            s = r->parentId;
        }
        return s;
    });
    for (auto &tool : BrowserTool::all([this]() -> IBrowser * { return m_browser; }))
        m_tools->add(std::move(tool));
}

} // namespace skyrix
