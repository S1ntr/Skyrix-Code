pragma Singleton
import QtQuick
import Skyrix

// One slow clock for every looping effect (a working agent's pulse, the travelling signal).
// An animation would redraw the whole window at the monitor's full rate (180 times a second
// on a 180 Hz one) for as long as an agent works; this moves all of them together in
// `fps` steps a second, and stops when nothing uses it.
QtObject {
    id: ambient
    readonly property int fps: 24
    property int users: 0
    // 0..1 over Theme.motionShimmer, again and again.
    property real phase: 0
    readonly property bool running: users > 0 && Theme.ambient
    onRunningChanged: if (!running) phase = 0

    // Worked out once here for everything that shows them; both start and rest at 1.
    readonly property real breath: 0.675 + 0.325 * Math.cos(2 * Math.PI * phase) // 1 → 0.35 → 1
    readonly property real blink: 0.6 + 0.4 * Math.cos(4 * Math.PI * phase)      // twice, to 0.2

    readonly property Timer clock: Timer {
        interval: Math.round(1000 / ambient.fps)
        repeat: true
        running: ambient.running
        onTriggered: ambient.phase = (Date.now() % Theme.motionShimmer) / Theme.motionShimmer
    }
}
