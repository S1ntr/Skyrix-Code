import QtQuick
import Skyrix

// Project identity tile: two letters on a graphite plate. Projects are places,
// so they get a recognisable mark instead of a generic folder icon.
Rectangle {
    id: root
    property string name
    property int size: 20
    property bool active: false
    // Shown instead of letters (e.g. "folder-plus" when there is no project yet).
    property string iconName: ""

    implicitWidth: size
    implicitHeight: size
    radius: Math.round(size * 0.28)
    color: active ? Theme.bgKeycap : Theme.bgActive
    border.width: 1
    border.color: active ? Theme.borderStrong : Theme.border

    SxIcon {
        anchors.centerIn: parent
        visible: root.iconName.length > 0
        name: root.iconName
        size: Math.round(root.size * 0.5)
        color: root.active ? Theme.textPrimary : Theme.textSecondary
    }
    SxLabel {
        anchors.centerIn: parent
        visible: root.iconName.length === 0
        text: Workspace.monogram(root.name)
        font.pixelSize: Math.round(root.size * 0.42)
        font.weight: Theme.fontWeightSemibold
        font.letterSpacing: 0.2
        color: root.active ? Theme.textPrimary : Theme.textSecondary
    }
}
