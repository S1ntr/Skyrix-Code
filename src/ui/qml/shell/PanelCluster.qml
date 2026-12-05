import QtQuick
import Skyrix

// The side panel's controls at the right end of the top bar: an icon per panel, a
// hairline, then show/hide for the whole side panel (the mirror of the sidebar's
// button). Always the same size and always at the window's right edge (in the side
// panel's bar when it is open, in the centre's bar when it is hidden), so the icons
// never move when the panel is resized, rearranged or hidden.
Row {
    id: root
    property bool panelOpen: true
    signal panelClicked(string panel)
    signal toggled()
    // Centre of a panel's icon in `item`'s coordinates (where a minimized panel folds to).
    function iconCenter(panel, item) {
        for (let i = 0; i < icons.count; ++i) {
            const b = icons.itemAt(i)
            if (b && b.modelData.panel === panel) return b.mapToItem(item, b.width / 2, b.height / 2)
        }
        return root.mapToItem(item, root.width / 2, root.height / 2)
    }

    spacing: Theme.spaceSm

    Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        Repeater {
            id: icons
            model: [
                { panel: "files",    icon: "folder",   tip: qsTr("Files") },
                { panel: "terminal", icon: "terminal", tip: qsTr("Terminal") },
                { panel: "browser",  icon: "globe",    tip: qsTr("Browser") },
                { panel: "session",  icon: "info", tip: qsTr("Info") },
                { panel: "sidechat", icon: "message",  tip: qsTr("Side chat") }
            ]
            delegate: SxIconButton {
                id: button
                required property var modelData
                readonly property bool shown: root.panelOpen && Panels.panels.indexOf(modelData.panel) >= 0
                iconName: modelData.icon
                tooltip: busy ? qsTr("%1 · agent at work").arg(modelData.tip)
                       : asks ? qsTr("%1 · MCP servers wait for your approval").arg(modelData.tip)
                       : !shown && Panels.minimized.indexOf(modelData.panel) >= 0 ? qsTr("%1 · minimized").arg(modelData.tip)
                       : modelData.tip
                active: shown
                onClicked: root.panelClicked(modelData.panel)
                Rectangle {
                    anchors.fill: parent
                    z: -2 // under the button's own hover background
                    radius: Theme.radiusSm
                    color: Theme.bgActive
                    visible: button.shown
                }
                readonly property bool busy: Panels.busy.indexOf(modelData.panel) >= 0
                // The project's own MCP servers wait for approval (in the Info panel).
                readonly property bool asks: modelData.panel === "session" && (Mcp.pendingCount > 0 || Sessions.hooks.pending === true)
                // Minimized: its content lives on (a terminal keeps running), a click brings
                // it back where it was.
                Rectangle {
                    visible: !button.shown && !button.busy && button.modelData.panel !== "session" // nothing to keep
                             && Panels.minimized.indexOf(button.modelData.panel) >= 0
                    width: Theme.spaceXs
                    height: width
                    radius: width / 2
                    color: Theme.textMuted
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 1
                }
                Rectangle {
                    visible: button.asks && !button.busy
                    width: Theme.spaceXs + Theme.spaceXxs
                    height: width
                    radius: width / 2
                    color: Theme.warning
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: Theme.spaceXxs
                }
                // An agent is working in it (e.g. driving the browser): a click shows it live.
                SxSignalDot {
                    visible: button.busy
                    size: Theme.spaceXs + Theme.spaceXxs
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: Theme.spaceXxs
                }
            }
        }
    }
    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 1
        height: 16
        color: Theme.borderStrong
    }
    SxIconButton {
        anchors.verticalCenter: parent.verticalCenter
        iconName: "panel-right"
        tooltip: root.panelOpen ? qsTr("Hide side panel") : qsTr("Show side panel")
        onClicked: root.toggled()
    }
}
