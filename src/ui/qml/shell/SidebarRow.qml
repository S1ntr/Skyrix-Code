import QtQuick
import QtQuick.Templates as T
import Skyrix

T.ItemDelegate {
    id: root
    property string iconName
    property string subtitle: ""
    property bool active: false

    implicitHeight: subtitle.length > 0 ? 44 : Theme.sizeControlMd
    leftPadding: Theme.spaceSm
    rightPadding: Theme.spaceSm
    hoverEnabled: true

    contentItem: Row {
        spacing: Theme.spaceSm
        SxIcon {
            name: root.iconName
            anchors.verticalCenter: parent.verticalCenter
            color: root.active ? Theme.accent : Theme.textMuted
        }
        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - Theme.sizeIconMd - Theme.spaceSm
            SxLabel {
                width: parent.width
                text: root.text
                color: root.active ? Theme.textPrimary : Theme.textSecondary
            }
            SxLabel {
                width: parent.width
                visible: root.subtitle.length > 0
                text: root.subtitle
                muted: true
                font.pixelSize: Theme.fontSizeXs
            }
        }
    }

    background: Rectangle {
        radius: Theme.radiusMd
        color: root.active ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
    }
}
