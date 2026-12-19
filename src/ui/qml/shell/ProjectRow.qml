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
        // The project's tile; under the pointer the chevron that folds its sessions.
        Item {
            id: mono
            width: Theme.sizeIconMd
            height: Theme.sizeIconMd
            anchors.verticalCenter: parent.verticalCenter
            SxProjectIcon {
                anchors.centerIn: parent
                project: root.project.name
                opacity: root.hovered ? 0 : 1
                Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
            }
            SxIcon {
                anchors.centerIn: parent
                name: root.project.expanded ? "chevron-down" : "chevron-right"
                size: Theme.sizeIconSm
                color: Theme.textSecondary
                opacity: root.hovered ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
            }
        }
        // The name, and right after it a pin when the project is pinned to the top.
        Row {
            id: title
            anchors.left: mono.right
            anchors.leftMargin: Theme.spaceSm + Theme.spaceXxs // lines up with the session titles
            anchors.right: tail.left
            anchors.rightMargin: Theme.spaceXs
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spaceXs + Theme.spaceXxs
            readonly property bool pinned: root.project.pinned === true
            SxLabel {
                id: name
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, title.width - (title.pinned ? pin.width + title.spacing : 0))
                text: Workspace.projectLabel(root.project.name)
                font.weight: Theme.fontWeightMedium
                color: root.current || root.hovered ? Theme.textPrimary : Theme.textSecondary
            }
            SxIcon {
                id: pin
                visible: title.pinned
                anchors.verticalCenter: parent.verticalCenter
                name: "pin"
                size: Theme.sizeIconSm
                color: Theme.textMuted
                Accessible.name: qsTr("Pinned")
            }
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
