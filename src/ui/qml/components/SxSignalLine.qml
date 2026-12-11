import QtQuick
import Skyrix

// The signal: a flat accent hairline marking a live agent or a check in progress.
// `running` turns it into a quiet indeterminate bar (a solid segment travelling along a faint track).
Item {
    id: root
    property bool running: false
    implicitHeight: Theme.sizeSignal
    clip: true

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: Theme.signalStart
        opacity: root.running ? 0.25 : 1
    }

    Rectangle {
        id: sweep
        visible: root.running
        width: Math.max(48, root.width * 0.28)
        height: root.height
        radius: height / 2
        color: Theme.signalStart
        NumberAnimation on x {
            running: root.running && root.visible && !Theme.reduceMotion
            from: -sweep.width
            to: root.width
            duration: Theme.motionShimmer
            loops: Animation.Infinite
            easing.type: Easing.InOutQuad
        }
    }
}
