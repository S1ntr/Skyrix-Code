import QtQuick
import QtQuick.Controls.impl as Impl
import Skyrix

// Monochrome SVG icon from assets/icons, tinted with `color`.
Item {
    id: root
    property string name
    // Full URL of an SVG outside assets/icons (e.g. provider logos); overrides `name`.
    property string source: ""
    property int size: Theme.sizeIconMd
    property color color: Theme.textSecondary

    implicitWidth: size
    implicitHeight: size

    Impl.IconImage {
        anchors.fill: parent
        source: root.source.length > 0 ? root.source
              : root.name.length > 0 ? "qrc:/qt/qml/Skyrix/assets/icons/" + root.name + ".svg" : ""
        sourceSize: Qt.size(root.size, root.size)
        color: root.color
    }
}
