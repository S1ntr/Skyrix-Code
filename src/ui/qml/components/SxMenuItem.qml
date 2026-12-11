import QtQuick
import QtQuick.Templates as T
import Skyrix

T.MenuItem {
    id: root
    property string iconName: ""
    property string shortcutText: ""
    property bool destructive: false
    // A choice list (not a toggle): `selected` marks the current one with a check.
    property bool choice: false
    property bool selected: false

    implicitWidth: contentItem.implicitWidth + leftPadding + rightPadding
    implicitHeight: Theme.sizeControlMd
    leftPadding: Theme.spaceSm
    rightPadding: Theme.spaceSm
    hoverEnabled: true
    font.pixelSize: Theme.fontSizeMd

    // Icon column (always reserved, so labels line up), label, then the shortcut or
    // the choice check at the right edge.
    contentItem: Item {
        implicitWidth: iconSlot.width + Theme.spaceSm + label.implicitWidth
                       + (tail.width > 0 ? Theme.spaceXl + tail.width : 0)
        implicitHeight: label.implicitHeight
        Item {
            id: iconSlot
            width: Theme.sizeIconSm
            height: parent.height
            SxIcon {
                anchors.centerIn: parent
                name: root.iconName
                visible: root.iconName.length > 0
                color: !root.enabled ? Theme.textMuted : root.destructive ? Theme.danger : root.lit ? Theme.textPrimary : Theme.textSecondary
                Behavior on color { ColorAnimation { duration: Theme.motionFast } }
            }
        }
        SxLabel {
            id: label
            anchors.left: iconSlot.right
            anchors.leftMargin: Theme.spaceSm
            anchors.right: tail.left
            anchors.rightMargin: tail.width > 0 ? Theme.spaceMd : 0
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            font: root.font
            elide: Text.ElideRight
            color: !root.enabled ? Theme.textMuted : root.destructive ? Theme.danger : Theme.textPrimary
        }
        Item {
            id: tail
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: root.shortcutText.length > 0 ? keys.implicitWidth : root.choice ? Theme.sizeIconSm : 0
            height: parent.height
            SxKeycap {
                id: keys
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                sequence: root.shortcutText
                visible: root.shortcutText.length > 0
            }
            SxIcon {
                anchors.centerIn: parent
                name: "check"
                visible: root.choice && root.shortcutText.length === 0
                opacity: root.selected ? 1 : 0
                color: Theme.textPrimary
            }
        }
    }

    // Hover: a tone that stands out on the menu's own surface (bgHover equals it in some
    // themes), red-tinted for destructive items; it fades in and out.
    readonly property bool lit: (root.highlighted || root.hovered) && root.enabled
    background: Rectangle {
        radius: Theme.radiusSm
        color: !root.lit ? Qt.rgba(Theme.bgActive.r, Theme.bgActive.g, Theme.bgActive.b, 0)
             : root.destructive ? Qt.rgba(Theme.danger.r, Theme.danger.g, Theme.danger.b, 0.14)
             : Theme.bgActive
        Behavior on color { ColorAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
    }
}
