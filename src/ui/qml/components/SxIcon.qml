import QtQuick
import Skyrix

// Monochrome SVG icon from assets/icons, tinted with `color`. Rasterized by SvgIcon
// (C++) so that stroke lines land on whole pixels: crisp, not blurred.
Item {
    id: root
    property string name
    // Full URL of an SVG outside assets/icons (e.g. provider logos); overrides `name`.
    property string source: ""
    property int size: Theme.sizeIconMd
    property color color: Theme.textSecondary

    implicitWidth: size
    implicitHeight: size

    SvgIcon {
        anchors.fill: parent
        source: root.source.length > 0 ? root.source
              : root.name.length > 0 ? "qrc:/qt/qml/Skyrix/assets/icons/" + root.name + ".svg" : ""
        color: root.color
    }
}
