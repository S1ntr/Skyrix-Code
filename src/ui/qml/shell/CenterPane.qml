import QtQuick
import QtQuick.Layouts
import Skyrix

// Session canvas: breadcrumb header, then either a new-session draft or an open session.
Rectangle {
    id: root
    color: Theme.bgApp
    property bool leftCollapsed: false
    signal toggleLeft()
    signal toggleRight()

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
            SxIconButton {
                iconName: "panel-right"
                tooltip: qsTr("Toggle side panel")
                onClicked: root.toggleRight()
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
