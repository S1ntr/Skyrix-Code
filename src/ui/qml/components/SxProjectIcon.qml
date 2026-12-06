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
    // The project's own colour (Workspace.projectLooks), else graphite.
    readonly property string tint: iconName.length === 0 ? Workspace.projectColor(name) : ""
    readonly property color ink: {
        if (!tint) return active ? Theme.textPrimary : Theme.textSecondary
        const c = Qt.color(tint)
        return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b > 0.6 ? "#111111" : "#FFFFFF"
    }
    color: tint ? tint : active ? Theme.bgKeycap : Theme.bgActive
    border.width: tint ? 0 : 1
    border.color: active ? Theme.borderStrong : Theme.border
    Behavior on color { ColorAnimation { duration: Theme.motionNormal } }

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
        text: Workspace.monogram(Workspace.projectLabel(root.name))
        font.pixelSize: Math.round(root.size * 0.42)
        font.weight: Theme.fontWeightSemibold
        font.letterSpacing: 0.2
        color: root.ink
    }
}
