import QtQuick
import Skyrix

// Project identity tile: two letters on a graphite plate. Projects are places,
// so they get a recognisable mark instead of a generic folder icon.
Rectangle {
    id: root
    property string name
    property int size: 20
    property bool active: false

    implicitWidth: size
    implicitHeight: size
    radius: Math.round(size * 0.28)
    color: active ? Theme.bgKeycap : Theme.bgActive
    border.width: 1
    border.color: active ? Theme.borderStrong : Theme.border

    SxLabel {
        anchors.centerIn: parent
        text: Workspace.monogram(root.name)
        font.pixelSize: Math.round(root.size * 0.42)
        font.weight: Theme.fontWeightSemibold
        font.letterSpacing: 0.2
        color: root.active ? Theme.textPrimary : Theme.textSecondary
    }
}
