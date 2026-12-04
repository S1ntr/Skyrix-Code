import QtQuick
import Skyrix

// The side panel's controls at the right end of the top bar: panel icons, a hairline,
// then Split. Always the same size and always at the window's right edge (in the side
// panel's bar when it is open, in the centre's bar when it is hidden), so the icons
// never move when the panel is resized, split or hidden.
Row {
    id: root
    property string currentTab: "browser"
    property string bottomTab: ""
    property bool panelOpen: true
    signal tabClicked(string tab)
    signal tabPlaced(string pane, string tab)
    signal splitToggled()

    spacing: Theme.spaceSm

    PanelSwitcher {
        anchors.verticalCenter: parent.verticalCenter
        currentTab: root.currentTab
        bottomTab: root.bottomTab
        panelOpen: root.panelOpen
        onTabClicked: (tab) => root.tabClicked(tab)
        onTabPlaced: (pane, tab) => root.tabPlaced(pane, tab)
    }
    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 1
        height: 16
        color: Theme.borderStrong
    }
    Item {
        readonly property bool split: root.panelOpen && root.bottomTab.length > 0
        anchors.verticalCenter: parent.verticalCenter
        width: Theme.sizeControlMd
        height: Theme.sizeControlMd
        // Same active look as the panel icons.
        Rectangle { anchors.fill: parent; radius: Theme.radiusSm; color: Theme.bgActive; visible: parent.split }
        SxIconButton {
            anchors.fill: parent
            iconName: "panel-bottom"
            active: parent.split
            tooltip: parent.split ? qsTr("Close lower pane") : qsTr("Split")
            onClicked: root.splitToggled()
        }
    }
}
