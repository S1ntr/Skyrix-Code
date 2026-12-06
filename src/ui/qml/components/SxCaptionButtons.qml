import QtQuick
import QtQuick.Templates as T
import Skyrix

// Minimize, maximize/restore and close for the app's own title bar (Windows).
Row {
    id: root
    property var window: null
    readonly property bool maximized: window !== null && window.visibility === Window.Maximized

    component CaptionButton: T.AbstractButton {
        id: btn
        property bool danger: false
        implicitWidth: Theme.sizeCaptionButton
        implicitHeight: Theme.sizeTitleBar
        hoverEnabled: true
        focusPolicy: Qt.NoFocus
        readonly property color glyphColor: btn.danger && btn.hovered ? Theme.textOnAccent
                                                                       : btn.hovered ? Theme.textPrimary : Theme.textSecondary
        background: Rectangle {
            color: btn.danger ? (btn.down ? Qt.darker(Theme.danger, 1.15) : btn.hovered ? Theme.danger : "transparent")
                              : (btn.down ? Theme.bgActive : btn.hovered ? Theme.bgHover : "transparent")
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        }
    }

    CaptionButton {
        Accessible.name: qsTr("Minimize")
        onClicked: WindowChrome.minimize(root.window)
        contentItem: Item {
            Rectangle {
                width: Theme.sizeCaptionGlyph; height: 1
                x: Math.round((parent.width - width) / 2); y: Math.round(parent.height / 2)
                color: parent.parent.glyphColor
            }
        }
    }
    CaptionButton {
        id: maxBtn
        Accessible.name: root.maximized ? qsTr("Restore") : qsTr("Maximize")
        onClicked: WindowChrome.toggleMaximized(root.window)
        contentItem: Item {
            // Maximize: one square. Restore: a smaller one with the edges of another behind it.
            readonly property int g: Theme.sizeCaptionGlyph
            readonly property int x0: Math.round((width - g) / 2)
            readonly property int y0: Math.round((height - g) / 2)
            Rectangle { // back square: its top and right edge only
                visible: root.maximized
                x: parent.x0 + 2; y: parent.y0; width: parent.g - 2; height: 1
                color: maxBtn.glyphColor
            }
            Rectangle {
                visible: root.maximized
                x: parent.x0 + parent.g - 1; y: parent.y0; width: 1; height: parent.g - 2
                color: maxBtn.glyphColor
            }
            Rectangle {
                x: parent.x0; y: parent.y0 + (root.maximized ? 2 : 0)
                width: root.maximized ? parent.g - 2 : parent.g; height: width
                color: "transparent"; border.width: 1; border.color: maxBtn.glyphColor
            }
        }
    }
    CaptionButton {
        id: closeBtn
        danger: true
        Accessible.name: qsTr("Close")
        onClicked: root.window.close()
        contentItem: Item {
            Repeater {
                model: [45, -45]
                Rectangle {
                    required property int modelData
                    width: Math.round(Theme.sizeCaptionGlyph * Math.SQRT2); height: 1
                    x: Math.round((parent.width - width) / 2); y: Math.round(parent.height / 2)
                    rotation: modelData
                    antialiasing: true
                    color: closeBtn.glyphColor
                }
            }
        }
    }
}
