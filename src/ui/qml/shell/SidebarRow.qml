import QtQuick
import QtQuick.Templates as T
import Skyrix

// Single-line navigation row (New session, Settings…).
T.ItemDelegate {
    id: root
    property string iconName
    property string shortcut: ""
    property bool active: false

    implicitHeight: Theme.sizeControlMd + 2
    leftPadding: Theme.spaceSm + 2
    rightPadding: Theme.spaceSm
    hoverEnabled: true

    contentItem: Item {
        SxIcon {
            id: icon
            name: root.iconName
            size: Theme.sizeIconSm + 1
            anchors.verticalCenter: parent.verticalCenter
            color: root.active || root.hovered ? Theme.textPrimary : Theme.textSecondary
        }
        SxLabel {
            anchors.left: icon.right
            anchors.leftMargin: Theme.spaceSm + 2
            anchors.right: keys.left
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            color: root.active || root.hovered ? Theme.textPrimary : Theme.textSecondary
        }
        SxKeycap {
            id: keys
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            sequence: root.shortcut
            visible: root.shortcut.length > 0
            opacity: root.hovered ? 1 : 0.7
        }
    }

    background: Rectangle {
        radius: Theme.radiusSm
        color: root.active ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
    }
}
