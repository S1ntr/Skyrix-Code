import QtQuick
import QtQuick.Templates as T
import Skyrix

T.MenuItem {
    id: root
    property string iconName: ""
    property string shortcutText: ""
    property bool destructive: false

    implicitWidth: contentItem.implicitWidth + leftPadding + rightPadding
    implicitHeight: Theme.sizeControlMd
    leftPadding: Theme.spaceSm
    rightPadding: Theme.spaceSm
    hoverEnabled: true
    font.pixelSize: Theme.fontSizeMd

    contentItem: Row {
        spacing: Theme.spaceSm
        SxIcon {
            anchors.verticalCenter: parent.verticalCenter
            name: root.iconName
            visible: root.iconName.length > 0
            color: root.destructive ? Theme.danger : Theme.textSecondary
        }
        SxLabel {
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            font: root.font
            color: root.destructive ? Theme.danger : Theme.textPrimary
        }
        Item { width: Theme.spaceXl; height: 1; visible: root.shortcutText.length > 0 }
        SxLabel {
            anchors.verticalCenter: parent.verticalCenter
            text: root.shortcutText
            visible: root.shortcutText.length > 0
            muted: true
            font.pixelSize: Theme.fontSizeSm
        }
    }

    background: Rectangle {
        radius: Theme.radiusMd
        color: root.highlighted || root.hovered ? Theme.bgHover : "transparent"
    }
}
