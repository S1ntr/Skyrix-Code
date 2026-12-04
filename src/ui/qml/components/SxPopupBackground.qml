import QtQuick
import Skyrix

// Background for floating surfaces (menus, palette, dialogs, popovers): opaque
// elevated tone, strong hairline, soft drawn shadow. Plain rectangles only — no
// layer/MultiEffect, which rendered transparent on some GPUs.
Item {
    id: root
    property int radius: Theme.radiusLg

    Repeater {
        model: Theme.mode === "highContrast" ? 0 : 4
        delegate: Rectangle {
            required property int index
            readonly property int spread: (index + 1) * 3
            x: -spread
            y: -spread + 6 + index * 2
            width: root.width + 2 * spread
            height: root.height + 2 * spread
            radius: root.radius + spread
            color: "#000000"
            opacity: Theme.mode === "light" ? 0.035 : 0.12
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: Theme.bgElevated
        border.width: 1
        border.color: Theme.borderStrong
    }
}
