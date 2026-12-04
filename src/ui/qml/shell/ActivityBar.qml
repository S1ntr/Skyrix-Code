import QtQuick
import Skyrix

// Vertical icon strip on the right edge; switches side-panel tabs.
Rectangle {
    id: root
    property string currentTab: "browser"
    property string bottomTab: ""
    property bool panelOpen: true
    signal tabClicked(string tab)
    signal tabPlaced(string pane, string tab) // right-click: open above / below

    implicitWidth: Theme.sizeActivityBar
    color: Theme.bgSidebar

    Rectangle { width: 1; height: parent.height; color: Theme.border }

    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: (Theme.sizeTitleBar - Theme.sizeControlLg) / 2
        spacing: Theme.spaceXs

        Repeater {
            model: [
                { tab: "browser",  icon: "globe",    tip: qsTr("Browser") },
                { tab: "terminal", icon: "terminal", tip: qsTr("Terminal") },
                { tab: "files",    icon: "folder",   tip: qsTr("Files") },
                { tab: "editor",   icon: "file",     tip: qsTr("Editor") },
                { tab: "session",  icon: "activity", tip: qsTr("Session") }
            ]
            delegate: Item {
                id: slot
                required property var modelData
                width: Theme.sizeActivityBar
                height: Theme.sizeControlLg
                readonly property bool isActive: root.panelOpen && (root.currentTab === modelData.tab || root.bottomTab === modelData.tab)

                Rectangle {
                    width: 2
                    height: 16
                    radius: 1
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    color: Theme.textPrimary
                    opacity: slot.isActive ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                }
                SxIconButton {
                    anchors.centerIn: parent
                    size: Theme.sizeControlLg
                    iconSize: Theme.sizeIconLg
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
}
