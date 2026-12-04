import QtQuick
import QtQuick.Templates as T
import Skyrix

T.TabButton {
    id: root
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: Theme.sizeControlLg
    leftPadding: Theme.spaceMd
    rightPadding: Theme.spaceMd
    font.pixelSize: Theme.fontSizeMd
    font.weight: Theme.fontWeightMedium
    hoverEnabled: true

    contentItem: SxLabel {
        text: root.text
        font: root.font
        color: root.checked ? Theme.textPrimary : root.hovered ? Theme.textPrimary : Theme.textSecondary
        horizontalAlignment: Text.AlignHCenter
    }

    background: Rectangle {
        color: root.hovered && !root.checked ? Theme.bgHover : "transparent"
        radius: Theme.radiusSm
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.focusRing
    }
}
