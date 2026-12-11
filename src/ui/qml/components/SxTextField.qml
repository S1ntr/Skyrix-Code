import QtQuick
import QtQuick.Templates as T
import Skyrix

T.TextField {
    id: root
    property string iconName: ""
    property string shortcut: ""
    // "outlined" (default), "filled" (a quiet sunken field, outlined only while focused; the
    // sidebar search) or "plain" (no chrome, used inside palette header)
    property string variant: "outlined"

    implicitWidth: 240
    implicitHeight: Theme.sizeControlMd
    leftPadding: iconName.length > 0 ? Theme.spaceSm + Theme.sizeIconSm + Theme.spaceSm : Theme.spaceMd
    rightPadding: shortcut.length > 0 ? keycap.width + Theme.spaceMd : Theme.spaceMd
    color: Theme.textPrimary
    placeholderTextColor: Theme.textMuted
    selectionColor: Theme.accentMuted
    selectedTextColor: Theme.textPrimary
    font.pixelSize: Theme.fontSizeMd
    font.family: Theme.fontUiResolved
    verticalAlignment: TextInput.AlignVCenter
    selectByMouse: true
    hoverEnabled: true

    SxLabel {
        x: root.leftPadding
        width: root.width - root.leftPadding - root.rightPadding
        height: root.height
        text: root.placeholderText
        horizontalAlignment: root.horizontalAlignment
        verticalAlignment: Text.AlignVCenter
        color: root.placeholderTextColor
        font: root.font
        visible: !root.length && !root.preeditText
    }

    SxIcon {
        visible: root.iconName.length > 0
        name: root.iconName
        size: Theme.sizeIconSm
        x: root.variant === "plain" ? Theme.spaceSm + Theme.spaceMd : Theme.spaceSm + 1
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.textMuted
    }

    SxKeycap {
        id: keycap
        visible: root.shortcut.length > 0 && !root.activeFocus
        sequence: root.shortcut
        anchors.right: parent.right
        anchors.rightMargin: Theme.spaceSm
        anchors.verticalCenter: parent.verticalCenter
    }

    background: Rectangle {
        readonly property bool filled: root.variant === "filled"
        visible: root.variant !== "plain"
        radius: Theme.radiusSm
        color: root.activeFocus ? Theme.bgInput
             : filled ? (root.hovered ? Theme.bgActive : Theme.bgHover)
             : root.hovered ? Theme.bgHover : Theme.bgInput
        border.width: 1
        border.color: root.activeFocus ? Theme.focusRing : filled ? "transparent" : Theme.border
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }
    }
}
