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
    readonly property bool watching: root.session !== null && (Sessions.watchedAgent.id || "").length > 0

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
            SxProjectIcon { visible: root.project !== null; project: root.project ? root.project.name : ""; size: Theme.sizeIconLg }
            SxLabel {
                visible: root.project !== null
                text: root.project ? Workspace.projectLabel(root.project.name) : ""
                secondary: true
            }
            SxLabel { visible: root.project !== null; text: "/"; muted: true }
            SxLabel {
                id: sessionTitle
                text: root.session ? root.session.title : qsTr("New session")
                font.weight: root.watching ? Theme.fontWeightRegular : Theme.fontWeightMedium
                secondary: root.watching
                elide: Text.ElideRight
                Layout.fillWidth: !root.watching
                Layout.maximumWidth: root.watching ? implicitWidth : -1
                // Watching a subagent: the session's name leads back to it.
                MouseArea {
                    anchors.fill: parent
                    enabled: root.watching
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: Sessions.watchAgent("")
                }
            }
            SxLabel { visible: root.watching; text: "/"; muted: true }
            SxLabel {
                visible: root.watching
                text: Sessions.watchedAgent.title || ""
                font.weight: Theme.fontWeightMedium
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            SandboxBadge {
                visible: root.session !== null && !root.watching && (info.active === true || preparing)
                Layout.alignment: Qt.AlignVCenter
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

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            // The session's view stays alive under a watched subagent (scroll, draft).
            Loader {
                anchors.fill: parent
                visible: !root.watching
                sourceComponent: root.session ? sessionView : newView
            }
            Loader {
                anchors.fill: parent
                active: root.watching
                sourceComponent: AgentWatchView {}
            }
        }
    }

    Component { id: newView; NewSessionView {} }
    Component { id: sessionView; SessionView {} }
}
