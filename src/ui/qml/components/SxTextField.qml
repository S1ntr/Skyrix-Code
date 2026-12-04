import QtQuick
import QtQuick.Templates as T
import Skyrix

T.TextField {
    id: root
    property string iconName: ""

    implicitWidth: 240
    implicitHeight: Theme.sizeControlMd
    leftPadding: iconName.length > 0 ? Theme.spaceMd + Theme.sizeIconMd + Theme.spaceSm : Theme.spaceMd
    rightPadding: Theme.spaceMd
    color: Theme.textPrimary
    placeholderTextColor: Theme.textMuted
    selectionColor: Theme.accentMuted
    selectedTextColor: Theme.textPrimary
    font.pixelSize: Theme.fontSizeMd
    font.family: Theme.fontUiResolved
    verticalAlignment: TextInput.AlignVCenter
    selectByMouse: true

    SxLabel {
        x: root.leftPadding
        width: root.width - root.leftPadding - root.rightPadding
        height: root.height
        text: root.placeholderText
        color: root.placeholderTextColor
        font: root.font
        visible: !root.length && !root.preeditText
    }

    SxIcon {
        visible: root.iconName.length > 0
        name: root.iconName
        x: Theme.spaceMd
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.textMuted
    }

    background: Rectangle {
        radius: Theme.radiusMd
        color: Theme.bgInput
        border.width: root.activeFocus ? 2 : 1
        border.color: root.activeFocus ? Theme.focusRing : root.hovered ? Theme.borderStrong : Theme.border
    }
}
