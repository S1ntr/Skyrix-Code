import QtQuick
import Skyrix

// Provider identity tile: the provider's own mark (Simple Icons, CC0; Lobe Icons, MIT).
// A "-color" logo keeps its brand colours; a monochrome one takes the theme's text colour,
// so it reads in dark and light alike. A monogram only where no logo is available.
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
        readonly property bool brand: root.logo.indexOf("-color") >= 0
        size: Math.round(root.size * (brand ? 0.56 : 0.5))
        color: brand ? "transparent" : Theme.textPrimary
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
