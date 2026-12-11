import QtQuick
import QtQuick.Templates as T
import Skyrix

T.ToolButton {
    id: root
    property string iconName
    property string tooltip: ""
    property int size: Theme.sizeControlMd
    property int iconSize: Theme.sizeIconMd
    // Visual "selected" state (e.g. toggled panel).
    property bool active: false

    implicitWidth: size
    implicitHeight: size
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    Accessible.name: tooltip

    contentItem: Item {
        SxIcon {
            anchors.centerIn: parent
            name: root.iconName
            size: root.iconSize
            color: root.active || root.hovered ? Theme.textPrimary : Theme.textMuted
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        }
    }

    background: Rectangle {
        radius: Theme.radiusSm
        color: root.down ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.focusRing
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
    }

    // Made the first time the pointer comes over it: buttons are many, tooltips few.
    Loader {
        id: tip
        anchors.fill: parent // what the tooltip is placed by
        property bool wanted: false
        active: wanted
        sourceComponent: Item {
            SxToolTip {
                visible: root.tooltip.length > 0 && root.hovered
                text: root.tooltip
            }
        }
    }
    onHoveredChanged: if (hovered) tip.wanted = true
}
