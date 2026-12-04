import QtQuick
import Skyrix

// Vertical icon strip on the right edge, switches right-panel tabs.
Rectangle {
    id: root
    property string currentTab: "browser"
    property bool panelOpen: true
    signal tabClicked(string tab)

    implicitWidth: Theme.sizeActivityBar
    color: Theme.bgSidebar

    Rectangle { width: 1; height: parent.height; color: Theme.border }

    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Theme.spaceSm
        spacing: Theme.spaceXs

        Repeater {
            model: [
                { tab: "browser",  icon: "globe",    tip: qsTr("Browser") },
                { tab: "terminal", icon: "terminal", tip: qsTr("Terminal") },
                { tab: "files",    icon: "folder",   tip: qsTr("Files") },
                { tab: "session",  icon: "activity", tip: qsTr("Session") }
            ]
            delegate: Item {
                id: slot
                required property var modelData
                width: Theme.sizeActivityBar
                height: Theme.sizeControlLg
                readonly property bool isActive: root.panelOpen && root.currentTab === modelData.tab

                Rectangle {
                    width: 2
                    height: parent.height - Theme.spaceMd
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: parent.right
                    radius: 1
                    color: Theme.accent
                    visible: slot.isActive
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
            }
        }
    }
}
