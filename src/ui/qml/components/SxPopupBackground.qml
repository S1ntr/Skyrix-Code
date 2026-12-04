import QtQuick
import QtQuick.Effects
import Skyrix

// Background for floating surfaces (menus, palette, dialogs): elevated tone,
// strong hairline, one soft shadow. Depth everywhere else is tonal only.
Item {
    id: root
    property int radius: Theme.radiusLg

    Rectangle {
        id: shape
        anchors.fill: parent
        radius: root.radius
        color: Theme.bgElevated
        border.width: 1
        border.color: Theme.borderStrong
        layer.enabled: Theme.mode !== "highContrast"
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowColor: Theme.shadow
            shadowBlur: 1.0
            shadowVerticalOffset: Theme.shadowLgOffset
            blurMax: Theme.shadowLgBlur
            autoPaddingEnabled: true
        }
    }
}
