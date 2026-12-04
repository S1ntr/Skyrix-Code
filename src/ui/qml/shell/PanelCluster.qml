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

    spacing: Theme.spaceSm

    Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        Repeater {
            model: [
                { panel: "files",    icon: "folder",   tip: qsTr("Files") },
                { panel: "editor",   icon: "file",     tip: qsTr("Editor") },
                { panel: "terminal", icon: "terminal", tip: qsTr("Terminal") },
                { panel: "browser",  icon: "globe",    tip: qsTr("Browser") },
                { panel: "session",  icon: "activity", tip: qsTr("Session") }
            ]
            delegate: SxIconButton {
                id: button
                required property var modelData
                readonly property bool shown: root.panelOpen && Panels.panels.indexOf(modelData.panel) >= 0
                iconName: modelData.icon
                tooltip: modelData.tip
                active: shown
                onClicked: root.panelClicked(modelData.panel)
                Rectangle {
                    anchors.fill: parent
                    z: -2 // under the button's own hover background
                    radius: Theme.radiusSm
                    color: Theme.bgActive
                    visible: button.shown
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
