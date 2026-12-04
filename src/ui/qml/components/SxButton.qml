import QtQuick
import QtQuick.Templates as T
import Skyrix

// variant: "primary" (light-on-dark, the one main action) | "secondary" | "ghost" | "danger"
// Blue is reserved for the signal, so no variant is accent-filled.
T.Button {
    id: root
    property string variant: "secondary"
    property string iconName: ""
    property string shortcut: ""
    property bool round: false // a circle (icon-only), e.g. the composer's send

    // A disabled primary action is a quiet tonal shape, not a faded light block.
    readonly property bool _quiet: variant === "primary" && !enabled
    readonly property color _fg: _quiet ? Theme.textMuted
                               : variant === "primary" ? Theme.primaryText
                               : variant === "danger" ? Theme.danger
                               : variant === "ghost" && !hovered ? Theme.textSecondary
                               : Theme.textPrimary
    readonly property color _bg: {
        if (_quiet) return Theme.bgActive
        if (variant === "primary") return enabled && (hovered || down) ? Theme.primaryHover : Theme.primaryFill
        if (!enabled) return variant === "ghost" ? "transparent" : Theme.bgSurface
        if (variant === "ghost") return down ? Theme.bgActive : hovered ? Theme.bgHover : "transparent"
        return down ? Theme.bgActive : hovered ? Theme.bgHover : Theme.bgSurface
    }

    implicitHeight: Theme.sizeControlMd
    implicitWidth: Math.max(implicitHeight, implicitContentWidth + leftPadding + rightPadding)
    leftPadding: text.length > 0 ? Theme.spaceMd - (iconName.length > 0 ? 2 : 0) : Theme.spaceSm
    rightPadding: text.length > 0 ? Theme.spaceMd : Theme.spaceSm
    spacing: Theme.spaceSm - 2
    font.pixelSize: Theme.fontSizeMd
    font.weight: Theme.fontWeightMedium
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    opacity: enabled || _quiet ? 1 : 0.4

    // Centred in the button both ways (icon-only buttons are square).
    contentItem: Item {
        implicitWidth: row.implicitWidth
        implicitHeight: row.implicitHeight
        Row {
            id: row
            anchors.centerIn: parent
            spacing: root.spacing
            SxIcon {
                visible: root.iconName.length > 0
                name: root.iconName
                color: root._fg
                anchors.verticalCenter: parent.verticalCenter
            }
            SxLabel {
                visible: root.text.length > 0
                text: root.text
                font: root.font
                color: root._fg
                anchors.verticalCenter: parent.verticalCenter
            }
            SxKeycap {
                visible: root.shortcut.length > 0
                sequence: root.shortcut
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }

    background: Rectangle {
        radius: root.round ? height / 2 : Theme.radiusSm
        color: root._bg
        border.width: root.visualFocus ? 2 : (root.variant === "secondary" || root.variant === "danger" ? 1 : 0)
        border.color: root.visualFocus ? Theme.focusRing : Theme.borderStrong
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
    }
}
