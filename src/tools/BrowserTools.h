#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "tools/Tool.h"

namespace skyrix {

class IBrowser;

// The agent's hands in the side panel's browser: the browser of its session (sessions never
// share one), in a tab of its own so the user's page stays:
//   browser_open {url}            Network: opens a page
//   browser_snapshot {}           Read: page text, interactive elements with refs, console
//   browser_click {ref}           Execute: clicks an element from the last snapshot
//   browser_type {ref, text, submit?}  Execute: types into a field
//   browser_eval {script}         Execute: runs JavaScript in the page, returns the result
//   browser_storage {area?, key?} Read: cookies (not HttpOnly), localStorage, sessionStorage
//   browser_storage_set {area, op, key?, value?}  Execute: sets, removes or clears them
//   browser_viewport {width, height | preset}     Read: lays the page out at a window size
//   browser_network {url?}        Read: requests; with url, fetch/XHR response bodies
// Clicking, typing and scripts are asked for (and refused in Plan mode).
class BrowserTool : public ITool {
public:
    enum class Action {
        Open,
        Snapshot,
        Click,
        Type,
        Eval,
        Console,
        Network,
        Screenshot,
        Scroll,
        Press,
        Hover,
        Select,
        Wait,
        Navigate,
        Tabs,
        Storage,
        StorageSet,
        Viewport
    };
    using Source = std::function<IBrowser *()>;
    BrowserTool(Action action, Source browser);

    QString name() const override;
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override;
    bool available() const override;
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("globe"); }
    QString preview(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    // All five, for a registry.
    static std::vector<std::unique_ptr<ITool>> all(const Source &browser);

private:
    Action m_action;
    Source m_browser;
};

} // namespace skyrix
