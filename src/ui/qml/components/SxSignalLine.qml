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
        readonly property real eased: Ambient.phase < 0.5 ? 2 * Ambient.phase * Ambient.phase
                                                          : 1 - 2 * (1 - Ambient.phase) * (1 - Ambient.phase)
        x: root.running && Ambient.running ? -width + (root.width + width) * eased : 0
        readonly property SxAmbientUser travel: SxAmbientUser { active: root.running && root.visible }
    }
}
