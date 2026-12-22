import QtQuick
import Skyrix

// Small signal dot: an agent is working here. Breathes while `running`.
Rectangle {
    id: root
    property bool running: true
    property int size: 7

    implicitWidth: size
    implicitHeight: size
    radius: size / 2
    color: Theme.signalStart

    readonly property SxAmbientUser pulse: SxAmbientUser { active: root.running && root.visible }
    opacity: pulse.active ? Ambient.breath : 1
}
