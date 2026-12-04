import QtQuick
import QtQuick.Templates as T
import Skyrix

T.Switch {
    id: root
    implicitWidth: 30
    implicitHeight: 18
    hoverEnabled: true
    focusPolicy: Qt.TabFocus

    indicator: Rectangle {
        width: 30
        height: 18
        radius: 9
        color: root.checked ? Theme.primaryFill : Theme.bgActive
        border.width: root.visualFocus ? 2 : 1
        border.color: root.visualFocus ? Theme.focusRing : root.checked ? Theme.primaryFill : Theme.borderStrong
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }

        Rectangle {
            width: 12
            height: 12
            radius: 6
            y: 3
            x: root.checked ? parent.width - width - 3 : 3
            color: root.checked ? Theme.primaryText : Theme.textSecondary
            Behavior on x { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
        }
    }
    contentItem: Item {}
}
