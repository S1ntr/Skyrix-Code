import QtQuick
import QtQuick.Templates as T
import Skyrix

// A quiet vertical scroll bar: a thin rounded thumb that shows while scrolling or when the
// pointer is over it, and widens a little under the pointer. Attach with
// `T.ScrollBar.vertical: SxScrollBar {}` on a Flickable.
T.ScrollBar {
    id: root
    implicitWidth: 10
    implicitHeight: 10
    padding: 2
    minimumSize: 0.08
    policy: T.ScrollBar.AsNeeded
    visible: policy !== T.ScrollBar.AlwaysOff && size < 1.0
    hoverEnabled: true

    contentItem: Rectangle {
        implicitWidth: root.hovered || root.pressed ? 6 : 4
        x: root.width - width - root.padding
        width: implicitWidth
        radius: width / 2
        color: root.pressed ? Theme.textSecondary : Theme.textMuted
        opacity: root.active || root.hovered ? (root.hovered || root.pressed ? 0.7 : 0.45) : 0
        Behavior on opacity { NumberAnimation { duration: Theme.motionNormal } }
        Behavior on width { NumberAnimation { duration: Theme.motionFast } }
    }
}
