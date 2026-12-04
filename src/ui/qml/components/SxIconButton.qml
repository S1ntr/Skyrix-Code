import QtQuick
import QtQuick.Templates as T
import Skyrix

T.ToolButton {
    id: root
    property string iconName
    property string tooltip: ""
    property int size: Theme.sizeControlMd
    property int iconSize: Theme.sizeIconMd
    // Visual "selected" state (e.g. active tab in activity bar).
    property bool active: false

    implicitWidth: size
    implicitHeight: size
    focusPolicy: Qt.TabFocus
    hoverEnabled: true

    contentItem: Item {
        SxIcon {
            anchors.centerIn: parent
            name: root.iconName
            size: root.iconSize
            color: root.active ? Theme.textPrimary
                 : root.hovered ? Theme.textPrimary
                 : Theme.textSecondary
        }
    }

    background: Rectangle {
        radius: Theme.radiusMd
        color: root.down ? Theme.bgActive
             : root.active ? Theme.bgActive
             : root.hovered ? Theme.bgHover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.focusRing
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
    }

    SxToolTip {
        visible: root.tooltip.length > 0 && root.hovered
        text: root.tooltip
    }
}
