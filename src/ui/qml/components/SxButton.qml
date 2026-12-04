import QtQuick
import QtQuick.Templates as T
import Skyrix

// Text button. variant: "primary" | "secondary" | "ghost" | "danger"
T.Button {
    id: root
    property string variant: "secondary"
    property string iconName: ""

    readonly property color _fg: variant === "primary" ? Theme.textOnAccent
                               : variant === "danger" ? Theme.danger
                               : Theme.textPrimary
    readonly property color _bg: {
        // Disabled keeps the resting color; `opacity` conveys the state.
        if (!enabled) return variant === "primary" ? Theme.accent
                           : variant === "ghost" ? "transparent" : Theme.bgElevated
        if (variant === "primary") return down ? Theme.accentToken : hovered ? Theme.accentHover : Theme.accent
        if (variant === "ghost") return down ? Theme.bgActive : hovered ? Theme.bgHover : "transparent"
        if (variant === "danger") return down ? Theme.bgActive : hovered ? Theme.bgHover : Theme.bgElevated
        return down ? Theme.bgActive : hovered ? Theme.bgHover : Theme.bgElevated
    }

    implicitHeight: Theme.sizeControlMd
    implicitWidth: Math.max(implicitHeight, implicitContentWidth + leftPadding + rightPadding)
    leftPadding: Theme.spaceMd
    rightPadding: Theme.spaceMd
    spacing: Theme.spaceSm
    font.pixelSize: Theme.fontSizeMd
    font.weight: Theme.fontWeightMedium
    focusPolicy: Qt.TabFocus
    opacity: enabled ? 1 : 0.5

    contentItem: Row {
        spacing: root.spacing
        SxIcon {
            visible: root.iconName.length > 0
            name: root.iconName
            color: root._fg
            anchors.verticalCenter: parent.verticalCenter
        }
        SxLabel {
            text: root.text
            font: root.font
            color: root._fg
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    background: Rectangle {
        radius: Theme.radiusMd
        color: root._bg
        border.width: root.visualFocus ? 2 : (root.variant === "secondary" || root.variant === "danger" ? 1 : 0)
        border.color: root.visualFocus ? Theme.focusRing : Theme.border
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
    }
}
