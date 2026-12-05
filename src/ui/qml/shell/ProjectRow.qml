import QtQuick
import QtQuick.Templates as T
import Skyrix

// Project header in the sidebar: the destination sessions run in.
// Click toggles the session list; "+" starts a new session here.
T.ItemDelegate {
    id: root
    property var project
    property bool current: false
    signal newSessionClicked()
    signal menuRequested(Item anchor) // the "…" button

    implicitHeight: Theme.sizeControlLg
    leftPadding: Theme.spaceXs + 2
    rightPadding: Theme.spaceXs
    hoverEnabled: true

    contentItem: Item {
        SxIcon {
            id: chevron
            anchors.verticalCenter: parent.verticalCenter
            name: root.project.expanded ? "chevron-down" : "chevron-right"
            size: 12
            color: Theme.textMuted
        }
        SxMonogram {
            id: mono
            anchors.left: chevron.right
            anchors.leftMargin: Theme.spaceXs + 1
            anchors.verticalCenter: parent.verticalCenter
            name: root.project.name
            active: root.current
        }
        SxLabel {
            anchors.left: mono.right
            anchors.leftMargin: Theme.spaceSm
            anchors.right: tail.left
            anchors.rightMargin: Theme.spaceXs
            anchors.verticalCenter: parent.verticalCenter
            text: Workspace.projectLabel(root.project.name)
            font.weight: Theme.fontWeightMedium
            color: root.current || root.hovered ? Theme.textPrimary : Theme.textSecondary
        }
        // Count of sessions; on hover the project's actions (new session, menu).
        Row {
            id: tail
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            height: Theme.sizeControlSm
            SxLabel {
                visible: !root.hovered && !root.project.expanded && root.project.sessions.length > 0
                width: Theme.sizeControlSm
                height: parent.height
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: root.project.sessions.length
                muted: true
                font.pixelSize: Theme.fontSizeXs
                font.features: { "tnum": 1 }
            }
            SxIconButton {
                visible: root.hovered
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                iconName: "plus"
                tooltip: qsTr("New session in %1").arg(root.project.name)
                onClicked: root.newSessionClicked()
            }
            SxIconButton {
                id: moreButton
                visible: root.hovered
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                iconName: "more"
                onClicked: root.menuRequested(moreButton)
            }
        }
    }

    background: Rectangle {
        radius: Theme.radiusSm
        color: root.hovered ? Theme.bgHover : "transparent"
    }
}
