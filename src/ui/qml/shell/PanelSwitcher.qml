import QtQuick
import Skyrix

// Side panel icons in the top bar. Click shows a panel (again: hides the side
// panel); right-click places it in the upper or lower pane.
Row {
    id: root
    property string currentTab: "browser"
    property string bottomTab: ""
    property bool panelOpen: true
    signal tabClicked(string tab)
    signal tabPlaced(string pane, string tab)

    spacing: 2

    Repeater {
        model: [
            { tab: "files",    icon: "folder",   tip: qsTr("Files") },
            { tab: "editor",   icon: "file",     tip: qsTr("Editor") },
            { tab: "terminal", icon: "terminal", tip: qsTr("Terminal") },
            { tab: "browser",  icon: "globe",    tip: qsTr("Browser") },
            { tab: "session",  icon: "activity", tip: qsTr("Session") }
        ]
        delegate: Item {
            id: slot
            required property var modelData
            width: Theme.sizeControlMd
            height: Theme.sizeControlMd
            readonly property bool isActive: root.panelOpen && (root.currentTab === modelData.tab || root.bottomTab === modelData.tab)

            Rectangle {
                anchors.fill: parent
                radius: Theme.radiusSm
                color: Theme.bgActive
                visible: slot.isActive
            }
            SxIconButton {
                anchors.fill: parent
                iconName: slot.modelData.icon
                tooltip: slot.modelData.tip
                active: slot.isActive
                onClicked: root.tabClicked(slot.modelData.tab)
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: placeMenu.popup()
            }
            SxMenu {
                id: placeMenu
                SxMenuItem { text: qsTr("Open above"); iconName: "panel-right"; onTriggered: root.tabPlaced("top", slot.modelData.tab) }
                SxMenuItem { text: qsTr("Open below"); iconName: "panel-bottom"; onTriggered: root.tabPlaced("bottom", slot.modelData.tab) }
            }
        }
    }
}
