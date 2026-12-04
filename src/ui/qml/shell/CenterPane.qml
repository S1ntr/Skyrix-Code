import QtQuick
import QtQuick.Layouts
import Skyrix

// Session canvas: breadcrumb header, then either a new-session draft or an open session.
Rectangle {
    id: root
    color: Theme.bgApp
    property bool leftCollapsed: false
    // Side panel state for the panel icons in the top bar.
    property string panelTab: "browser"
    property string panelBottomTab: ""
    property bool panelOpen: true
    signal toggleLeft()
    signal panelClicked(string tab)
    signal panelPlaced(string pane, string tab)
    signal splitRequested()

    readonly property var project: Workspace.currentProject
    readonly property var session: Workspace.currentSession

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeTitleBar
            Layout.leftMargin: Theme.spaceMd
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceSm
            SxIconButton {
                visible: root.leftCollapsed
                iconName: "panel-left"
                tooltip: qsTr("Show sidebar")
                onClicked: root.toggleLeft()
            }
            SxMonogram { visible: root.project !== null; name: root.project ? root.project.name : ""; size: 18 }
            SxLabel {
                visible: root.project !== null
                text: root.project ? root.project.name : ""
                secondary: true
            }
            SxLabel { visible: root.project !== null; text: "/"; muted: true }
            SxLabel {
                text: root.session ? root.session.title : qsTr("New session")
                font.weight: Theme.fontWeightMedium
                Layout.fillWidth: true
            }
            // Side panel hidden: its controls stay at the same place, here.
            PanelCluster {
                visible: !root.panelOpen
                Layout.alignment: Qt.AlignVCenter
                currentTab: root.panelTab
                bottomTab: root.panelBottomTab
                panelOpen: false
                onTabClicked: (tab) => root.panelClicked(tab)
                onTabPlaced: (pane, tab) => root.panelPlaced(pane, tab)
                onSplitToggled: root.splitRequested()
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            sourceComponent: root.session ? sessionView : newView
        }
    }

    Component { id: newView; NewSessionView {} }
    Component { id: sessionView; SessionView {} }
}
