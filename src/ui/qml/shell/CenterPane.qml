import QtQuick
import QtQuick.Layouts
import Skyrix

// Session canvas: breadcrumb header, then either a new-session draft or an open session.
Rectangle {
    id: root
    color: Theme.bgApp
    property bool leftCollapsed: false
    property bool panelOpen: true
    signal toggleLeft()
    signal panelClicked(string panel)
    signal togglePanel()

    readonly property var project: Workspace.currentProject
    readonly property var session: Workspace.currentSession

    // Own title bar (Windows): empty parts of the header move the window.
    SxWindowDragArea { width: parent.width; height: Theme.sizeTitleBar }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeTitleBar
            Layout.leftMargin: Theme.spaceMd
            // Side panel hidden: the window buttons sit at this bar's right end.
            Layout.rightMargin: Theme.spaceSm + (root.panelOpen || !WindowChrome.customFrame ? 0 : 3 * Theme.sizeCaptionButton)
            spacing: Theme.spaceSm
            SxIconButton {
                visible: root.leftCollapsed
                iconName: "panel-left"
                tooltip: qsTr("Show sidebar")
                onClicked: root.toggleLeft()
            }
            SxProjectIcon { visible: root.project !== null; project: root.project ? root.project.name : ""; size: Theme.sizeIconSm }
            SxLabel {
                visible: root.project !== null
                text: root.project ? Workspace.projectLabel(root.project.name) : ""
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
                panelOpen: false
                onPanelClicked: (panel) => root.panelClicked(panel)
                onToggled: root.togglePanel()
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
