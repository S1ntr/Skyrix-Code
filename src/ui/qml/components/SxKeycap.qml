import QtQuick
import Skyrix

// Keyboard shortcut rendered as keycaps. sequence: "Ctrl+Alt+B" → [Ctrl][Alt][B]
Row {
    id: root
    property string sequence
    spacing: Theme.spaceXxs

    Repeater {
        model: root.sequence.length > 0 ? root.sequence.split("+") : []
        delegate: Rectangle {
            required property string modelData
            implicitWidth: Math.max(18, key.implicitWidth + 2 * Theme.spaceXs + 2)
            implicitHeight: 18
            radius: Theme.radiusXs
            color: Theme.bgKeycap
            border.width: 1
            border.color: Theme.borderStrong

            SxLabel {
                id: key
                anchors.centerIn: parent
                text: parent.modelData
                secondary: true
                font.pixelSize: Theme.fontSizeXs
                font.weight: Theme.fontWeightMedium
            }
        }
    }
}
