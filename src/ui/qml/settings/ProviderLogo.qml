import QtQuick
import Skyrix

// Provider identity tile: the provider's own mark (Simple Icons, CC0) tinted to
// the theme, or a monogram where no logo is licensed for use.
Rectangle {
    id: root
    property string logo
    property string monogram
    property int size: 36
    property bool dimmed: false

    implicitWidth: size
    implicitHeight: size
    radius: Theme.radiusLg - 2
    color: Theme.bgKeycap
    border.width: 1
    border.color: Theme.border
    opacity: dimmed ? 0.7 : 1

    SxIcon {
        visible: root.logo.length > 0
        anchors.centerIn: parent
        size: Math.round(root.size * 0.5)
        color: Theme.textPrimary
        source: root.logo
    }
    SxLabel {
        visible: root.logo.length === 0
        anchors.centerIn: parent
        text: root.monogram
        font.pixelSize: Math.round(root.size * 0.36)
        font.weight: Theme.fontWeightSemibold
        font.letterSpacing: 0.3
    }
}
